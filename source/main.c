// DSiBlox - a Roblox-style place player for Nintendo DS/DSi (libnds + Lua)
// Put your places in /DSiBlox/ (or /Roroblox/) on the SD card (.rbxlx / XML .rbxl).
//
// Splash : touch the screen or press A
// Menu   : tap a game / UP-DOWN, A or PLAY to start, SELECT = refresh list
// Game   : D-PAD move, A jump, drag the pad on the bottom screen = camera,
//          L/R turn camera, X/Y zoom, SELECT respawn, START or the logo = menu
#include <nds.h>
#include <fat.h>
#include <dirent.h>
#include <sys/stat.h>
#include <errno.h>
#ifdef HAVE_DSWIFI
#include <dswifi9.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <ctype.h>
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"

#define S        0.25f      // 1 stud = 0.25 GL units
#define MAXP     800
#define MAXF     64
#define MAXS     24
#define MAXSRC   8000
#define MAXLOG   9
#define MAXDRAW  150        // DS limit ~6144 vertices per frame
#define WIN      7.5f       // GL vertex range is +-8, so big parts are clipped to a window
#define MAXREAD  (1536*1024)
#define MAXFX    16
#define MAXPT    56

enum { SH_BLOCK = 0, SH_BALL = 1, SH_CYL = 2, SH_WEDGE = 3 };

typedef struct {
    float x, y, z, hx, hy, hz;        // center + world half extents (AABB)
    float lhx, lhy, lhz;              // local half sizes
    float trans, vy, rs, rc;
    float rot[9];
    u16 col;
    u8 shape, solid, vis, listen, touching, stud, rotated, yawonly, anchored, asleep, seat, model;
    char name[24];
} Part;
typedef struct { char *src; int part; int model; } Script;
typedef struct { char name[24]; int parent; u8 alive; } Model;
typedef struct { int part, kind; } Emitter;
typedef struct { float x, y, z, vx, vy, vz; short life; u16 col; float size; } Particle;

static Part parts[MAXP];
static int  nparts;
static Script scripts[MAXS];
static int  nscripts;
static Emitter emit[MAXFX];
static int  nemit;
static Model models[64];
static int  nmodels = 1;                 // index 0 = Workspace
static struct { char name[16]; char val[12]; } stats[4];
static int  nstats, jumpReq;
typedef struct { int sens, view, fps, coords, invert, studs, shadows, particles; } Cfg;
static Cfg cfg = {5, 5, 0, 1, 0, 1, 1, 1};
static float viewWin = 15.0f;
static int   maxDraw = 150;
static void applyCfg(void) { viewWin = 3.0f + (cfg.view - 1) * 3.0f; maxDraw = 90 + cfg.view * 12; }   // 12..60 studs
static void saveCfg(void) { FILE *f = fopen("/DSiBlox/settings.cfg", "wb"); if (f) { fwrite(&cfg, sizeof cfg, 1, f); fclose(f); } }
static void loadCfg(void) {
    FILE *f = fopen("/DSiBlox/settings.cfg", "rb");
    if (!f) return;
    Cfg c;
    if (fread(&c, sizeof c, 1, f) == 1 && c.sens >= 1 && c.sens <= 10 && c.view >= 1 && c.view <= 5) cfg = c;
    fclose(f);
}
static u16  limbCol[6];
static const u16 LIMB_DEFAULT[6] = { RGB15(30, 25, 6), RGB15(1, 13, 21), RGB15(30, 25, 6), RGB15(30, 25, 6), RGB15(9, 18, 9), RGB15(9, 18, 9) };
static int inModel(int m, int anc) {
    if (anc == 0) return 1;
    for (int g = 0; m > 0 && g < 70; g++) { if (m == anc) return 1; m = models[m].parent; }
    return 0;
}
static Particle pts[MAXPT];
static char files[MAXF][64];
static u8   fdir[MAXF];
static const char *DIRS[2] = {"/DSiBlox", "/Roroblox"};
static int  fkb[MAXF];
static int  nfiles;
static char logbuf[MAXLOG][32];
static int  nlog;
static float spawnX = 0, spawnY = 5 * S, spawnZ = 0;
static char placeName[64];
static int  skyR = 12, skyG = 22, skyB = 31, ambient = 16;
static char msgText[80];
static int  msgKind, msgTimer;

static float px, py, pz, vy;
static float plHealth = 100, plWalk = 16, plJump = 50;
static int   needRespawn, sitting, seatCool;
static int   nearIdx[160], nnear;
typedef struct { char who[16]; char text[64]; int age; } ChatMsg;
static ChatMsg chatLog[8];
static int   nchat, extraLoad, chatOpen;
static float camE[3], camF[3], camR[3], camU[3];
static void subFlush(void);

static void addLog(const char *m) {
    if (nlog == MAXLOG) { memmove(logbuf[0], logbuf[1], 32 * (MAXLOG - 1)); nlog--; }
    strncpy(logbuf[nlog], m, 31); logbuf[nlog][31] = 0; nlog++;
}
static void addLogWrap(const char *m) {
    if (!m) return;
    char b[32]; int n = strlen(m);
    for (int o = 0; o < n && o < 93; o += 31) {
        strncpy(b, m + o, 31); b[31] = 0;
        for (char *c = b; *c; c++) if (*c == '\n') *c = ' ';
        addLog(b);
    }
}

// ------------------------------------------------------------ icon data ----
static const u8  ICON_PIX[512] = { 255,0,0,0,0,0,0,0,0,0,0,0,0,0,0,255,240,0,0,0,0,0,0,0,0,0,0,0,0,0,0,15,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,128,0,0,0,0,0,0,0,153,153,153,153,153,153,153,136,40,137,153,153,153,153,153,153,153,153,153,153,153,153,136,34,34,40,137,153,153,153,153,153,153,153,153,153,153,136,34,40,136,34,40,137,153,153,153,153,0,0,0,0,136,34,40,133,85,136,34,40,128,0,0,0,0,0,0,136,34,40,133,85,85,85,136,34,40,128,0,0,0,0,8,34,34,34,136,85,85,88,130,34,34,40,0,0,0,0,8,136,34,34,34,136,88,130,34,34,40,136,0,0,0,0,8,51,136,34,34,34,130,34,34,40,132,72,0,0,153,153,152,51,51,136,34,34,34,34,40,132,68,72,153,153,153,153,152,51,163,51,136,34,34,40,132,68,68,72,153,153,153,153,152,51,58,51,51,136,40,132,68,68,68,72,153,153,0,0,8,51,51,163,51,51,132,68,68,68,68,72,0,0,0,0,8,51,51,51,51,51,132,68,68,68,68,72,0,0,0,0,8,51,51,51,51,51,132,68,68,68,68,72,0,0,0,0,8,51,51,51,51,51,132,68,68,68,68,72,0,0,0,0,8,51,51,51,51,51,132,68,68,68,68,72,0,0,153,153,152,51,51,51,51,51,132,68,68,68,68,72,153,153,153,153,152,51,51,51,51,51,132,68,68,68,68,72,153,153,153,153,152,51,51,51,51,51,132,68,68,68,68,72,153,153,0,0,0,136,51,51,51,51,132,68,68,68,72,128,0,0,0,0,0,0,136,51,51,51,132,68,68,72,128,0,0,0,0,0,0,0,0,136,51,51,132,68,72,128,0,0,0,0,0,0,0,0,0,0,136,51,132,72,128,0,0,0,0,0,0,0,0,0,0,0,0,136,136,128,0,0,0,0,0,0,153,153,153,153,153,153,153,153,137,153,153,153,153,153,153,153,249,153,153,153,153,153,153,153,153,153,153,153,153,153,153,159,255,153,153,153,153,153,153,153,153,153,153,153,153,153,153,255 };
static const u16 ICON_PAL[16]  = { 0x1841,0x7FFF,0x31FF,0x18DA,0x1471,0x235F,0x3327,0x7E08,0x0C21,0x34A3,0x4ABF,0x7F37,0x3D6B,0x67FF,0x5D45,0x0000 };

static const char *entryName(int i) { return i == 0 ? "Demo World" : files[i - 1]; }
static int entryKB(int i) { return i == 0 ? 0 : fkb[i - 1]; }

// ======================= software UI for the bottom screen =======================
static const u8 FONT[128][8] = {
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0},
{24,60,60,24,24,0,24,0},
{54,54,0,0,0,0,0,0},
{54,54,127,54,127,54,54,0},
{12,62,3,30,48,31,12,0},
{0,99,51,24,12,102,99,0},
{28,54,28,110,59,51,110,0},
{6,6,3,0,0,0,0,0},
{24,12,6,6,6,12,24,0},
{6,12,24,24,24,12,6,0},
{0,102,60,255,60,102,0,0},
{0,12,12,63,12,12,0,0},
{0,0,0,0,0,12,12,6},
{0,0,0,63,0,0,0,0},
{0,0,0,0,0,12,12,0},
{96,48,24,12,6,3,1,0},
{62,99,115,123,111,103,62,0},
{12,14,12,12,12,12,63,0},
{30,51,48,28,6,51,63,0},
{30,51,48,28,48,51,30,0},
{56,60,54,51,127,48,120,0},
{63,3,31,48,48,51,30,0},
{28,6,3,31,51,51,30,0},
{63,51,48,24,12,12,12,0},
{30,51,51,30,51,51,30,0},
{30,51,51,62,48,24,14,0},
{0,12,12,0,0,12,12,0},
{0,12,12,0,0,12,12,6},
{24,12,6,3,6,12,24,0},
{0,0,63,0,0,63,0,0},
{6,12,24,48,24,12,6,0},
{30,51,48,24,12,0,12,0},
{62,99,123,123,123,3,30,0},
{12,30,51,51,63,51,51,0},
{63,102,102,62,102,102,63,0},
{60,102,3,3,3,102,60,0},
{31,54,102,102,102,54,31,0},
{127,70,22,30,22,70,127,0},
{127,70,22,30,22,6,15,0},
{60,102,3,3,115,102,124,0},
{51,51,51,63,51,51,51,0},
{30,12,12,12,12,12,30,0},
{120,48,48,48,51,51,30,0},
{103,102,54,30,54,102,103,0},
{15,6,6,6,70,102,127,0},
{99,119,127,127,107,99,99,0},
{99,103,111,123,115,99,99,0},
{28,54,99,99,99,54,28,0},
{63,102,102,62,6,6,15,0},
{30,51,51,51,59,30,56,0},
{63,102,102,62,54,102,103,0},
{30,51,7,14,56,51,30,0},
{63,45,12,12,12,12,30,0},
{51,51,51,51,51,51,63,0},
{51,51,51,51,51,30,12,0},
{99,99,99,107,127,119,99,0},
{99,99,54,28,28,54,99,0},
{51,51,51,30,12,12,30,0},
{127,99,49,24,76,102,127,0},
{30,6,6,6,6,6,30,0},
{3,6,12,24,48,96,64,0},
{30,24,24,24,24,24,30,0},
{8,28,54,99,0,0,0,0},
{0,0,0,0,0,0,0,255},
{12,12,24,0,0,0,0,0},
{0,0,30,48,62,51,110,0},
{7,6,6,62,102,102,59,0},
{0,0,30,51,3,51,30,0},
{56,48,48,62,51,51,110,0},
{0,0,30,51,63,3,30,0},
{28,54,6,15,6,6,15,0},
{0,0,110,51,51,62,48,31},
{7,6,54,110,102,102,103,0},
{12,0,14,12,12,12,30,0},
{48,0,48,48,48,51,51,30},
{7,6,102,54,30,54,103,0},
{14,12,12,12,12,12,30,0},
{0,0,51,127,127,107,99,0},
{0,0,31,51,51,51,51,0},
{0,0,30,51,51,51,30,0},
{0,0,59,102,102,62,6,15},
{0,0,110,51,51,62,48,120},
{0,0,59,110,102,6,15,0},
{0,0,62,3,30,48,31,0},
{8,12,62,12,12,44,24,0},
{0,0,51,51,51,51,110,0},
{0,0,51,51,51,30,12,0},
{0,0,99,107,127,127,54,0},
{0,0,99,54,28,54,99,0},
{0,0,51,51,51,62,48,31},
{0,0,63,25,12,38,63,0},
{56,12,12,7,12,12,56,0},
{24,24,24,0,24,24,24,0},
{7,12,12,56,12,12,7,0},
{110,59,0,0,0,0,0,0},
{0,0,0,0,0,0,0,0}
};
static u16 sbuf[256 * 192];
#define C16(r, g, b) ((u16)(RGB15((r) >> 3, (g) >> 3, (b) >> 3) | 0x8000))
static const u16 WHITE16 = 0xFFFF;

static void sRect(int x, int y, int w, int h, u16 c) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > 256) w = 256 - x;
    if (y + h > 192) h = 192 - y;
    if (w <= 0 || h <= 0) return;
    for (int j = y; j < y + h; j++) { u16 *p = &sbuf[j * 256 + x]; for (int i = 0; i < w; i++) p[i] = c; }
}
static void sPix(int x, int y, u16 c) { if ((unsigned)x < 256 && (unsigned)y < 192) sbuf[y * 256 + x] = c; }
static void sRRect(int x, int y, int w, int h, u16 c) { sRect(x + 1, y, w - 2, h, c); sRect(x, y + 1, w, h - 2, c); }
static void sGrad(int x, int y, int w, int h, int r1, int g1, int b1, int r2, int g2, int b2) {
    for (int j = 0; j < h; j++) {
        int t = h > 1 ? j * 255 / (h - 1) : 0;
        sRect(x, y + j, w, 1, C16(r1 + (r2 - r1) * t / 255, g1 + (g2 - g1) * t / 255, b1 + (b2 - b1) * t / 255));
    }
}
static void sChar(int x, int y, int ch, u16 col, int sc) {
    const u8 *g = FONT[ch & 127];
    for (int r = 0; r < 8; r++) {
        u8 b = g[r]; if (!b) continue;
        for (int c = 0; c < 8; c++)
            if (b & (1 << c)) { if (sc == 1) sPix(x + c, y + r, col); else sRect(x + c * sc, y + r * sc, sc, sc, col); }
    }
}
static void sText(int x, int y, const char *s, u16 col, int sc) { for (; *s; s++, x += 8 * sc) sChar(x, y, *s, col, sc); }
static void sTextS(int x, int y, const char *s, u16 col, u16 sh, int sc) { sText(x + sc, y + sc, s, sh, sc); sText(x, y, s, col, sc); }
static int sTextW(const char *s, int sc) { return (int)strlen(s) * 8 * sc; }
static void sTextC(int cx, int y, const char *s, u16 col, u16 sh, int sc) {
    char b[40]; int mx = 248 / (8 * sc); if (mx > 38) mx = 38;
    strncpy(b, s, mx); b[mx] = 0;
    sTextS(cx - sTextW(b, sc) / 2, y, b, col, sh, sc);
}
static void sIcon(int x, int y, int size) {   // size 32 or 16 (nearest)
    int step = size == 32 ? 1 : 2;
    for (int j = 0; j < size; j++)
        for (int i = 0; i < size; i++) {
            int k = (j * step) * 32 + i * step;
            u8 b = ICON_PIX[k >> 1];
            int ix = (k & 1) ? (b & 15) : (b >> 4);
            if (ix == 15) continue;
            sPix(x + i, y + j, ICON_PAL[ix] | 0x8000);
        }
}
static void sCircle(int cx, int cy, int r, u16 c) {
    for (int dy = -r; dy <= r; dy++) {
        int w = (int)(sqrtf((float)(r * r - dy * dy)) + 0.5f);
        sRect(cx - w, cy + dy, 2 * w + 1, 1, c);
    }
}
static u16 bwOf(int ix) {
    switch (ix) {
        case 2: case 5: case 10: case 13: return C16(255, 255, 255);
        case 3: return C16(185, 185, 185);
        case 4: return C16(105, 105, 105);
        default: return 0;
    }
}
static void sLogoBW(int cx, int cy, int r) {   // black and white round DSiBlox button
    sCircle(cx, cy, r, C16(255, 255, 255));
    sCircle(cx, cy, r - 1, C16(0, 0, 0));
    for (int j = 0; j < 16; j++)
        for (int i = 0; i < 16; i++) {
            int k = (j * 2) * 32 + i * 2;
            u8 b = ICON_PIX[k >> 1];
            int ix = (k & 1) ? (b & 15) : (b >> 4);
            u16 c = bwOf(ix);
            if (c) sPix(cx - 8 + i, cy - 8 + j, c);
        }
}
static void sBtn(int x, int y, int w, int h, const char *label, int kind) {
    int t[3], b[3], bd[3];
    if (kind == 1) { int a[] = {130, 205, 70}, c[] = {55, 145, 30}, d[] = {35, 95, 20}; memcpy(t, a, 12); memcpy(b, c, 12); memcpy(bd, d, 12); }
    else if (kind == 0) { int a[] = {105, 170, 240}, c[] = {40, 100, 190}, d[] = {25, 65, 130}; memcpy(t, a, 12); memcpy(b, c, 12); memcpy(bd, d, 12); }
    else if (kind == 3) { int a[] = {235, 120, 105}, c[] = {185, 45, 40}, d[] = {110, 25, 25}; memcpy(t, a, 12); memcpy(b, c, 12); memcpy(bd, d, 12); }
    else { int a[] = {215, 220, 230}, c[] = {150, 158, 175}, d[] = {95, 100, 120}; memcpy(t, a, 12); memcpy(b, c, 12); memcpy(bd, d, 12); }
    sRRect(x, y, w, h, C16(bd[0], bd[1], bd[2]));
    sGrad(x + 1, y + 1, w - 2, h / 2, t[0], t[1], t[2], (t[0] + b[0]) / 2, (t[1] + b[1]) / 2, (t[2] + b[2]) / 2);
    sGrad(x + 1, y + 1 + h / 2, w - 2, h - 2 - h / 2, b[0] - 8, b[1] - 8, b[2] - 8, b[0], b[1], b[2]);
    sTextC(x + w / 2, y + (h - 8) / 2, label, WHITE16, kind == 2 ? C16(70, 75, 95) : C16(20, 40, 20), 1);
}

static u16 hashColor16(const char *s) {
    unsigned h = 5381;
    while (*s) h = h * 33 + (unsigned char)*s++;
    return RGB15(7 + (h & 15), 7 + ((h >> 4) & 15), 7 + ((h >> 8) & 15));
}
static u16 up16(u16 c) { return C16(((c & 31) << 3), (((c >> 5) & 31) << 3), (((c >> 10) & 31) << 3)); }

#define MENU_CARD_Y(i) (30 + (i) * 46)
static int menuFirst(int sel) { return sel < 3 ? 0 : sel - 2; }

static void uiSplash(int blink) {
    sGrad(0, 0, 256, 192, 18, 44, 104, 70, 130, 200);
    sIcon(112, 40, 32);
    sTextC(128, 82, "DSiBlox", WHITE16, C16(10, 20, 50), 2);
    sTextC(128, 104, "for Nintendo DSi", C16(200, 225, 255), C16(10, 20, 50), 1);
    if (blink) {
        sRRect(28, 128, 200, 30, C16(15, 40, 95));
        sRRect(30, 130, 196, 26, C16(50, 110, 190));
        sTextC(128, 135, "Press the screen or A", WHITE16, C16(15, 40, 95), 1);
        sTextC(128, 146, "to start", WHITE16, C16(15, 40, 95), 1);
    }
    sText(6, 182, "v3", C16(170, 200, 235), 1);
}

static void uiMenu(int sel, int n) {
    sGrad(0, 0, 256, 192, 238, 245, 252, 188, 211, 238);
    sGrad(0, 0, 256, 24, 76, 146, 226, 28, 84, 160);
    sRect(0, 24, 256, 1, C16(14, 48, 100));
    sIcon(4, 4, 16);
    sTextS(24, 8, "DSiBlox", WHITE16, C16(15, 40, 90), 1);
    sBtn(150, 3, 102, 18, "MULTIPLAYER", 1);
    int first = menuFirst(sel);
    for (int i = 0; i < 3; i++) {
        int e = first + i; if (e >= n) break;
        int y = MENU_CARD_Y(i), s = (e == sel);
        sRRect(6, y, 244, 42, s ? C16(255, 190, 30) : C16(150, 172, 205));
        sRRect(8, y + 2, 240, 38, s ? C16(255, 252, 232) : C16(255, 255, 255));
        u16 hc = e == 0 ? C16(80, 140, 250) : up16(hashColor16(entryName(e)));
        sRect(12, y + 5, 32, 32, C16(20, 30, 60));
        sRect(13, y + 6, 30, 30, hc);
        sIcon(20, y + 13, 16);
        char nm[32]; strncpy(nm, entryName(e), 20); nm[20] = 0;
        char *dot = strrchr(nm, '.'); if (dot && e > 0) *dot = 0;
        sText(52, y + 9, nm, C16(20, 45, 95), 1); sText(53, y + 9, nm, C16(20, 45, 95), 1);
        char sub[40];
        if (e == 0) snprintf(sub, sizeof sub, "Built-in sample");
        else snprintf(sub, sizeof sub, "%d KB place", entryKB(e));
        sText(52, y + 23, sub, C16(110, 122, 148), 1);
        if (s) sBtn(192, y + 8, 50, 26, "PLAY", 1);
    }
    if (first > 0) sText(124, 27, "^", C16(40, 90, 170), 1);
    if (first + 3 < n) sText(124, 168, "v", C16(40, 90, 170), 1);
    sGrad(0, 176, 256, 16, 60, 66, 82, 34, 38, 50);
    sText(6, 180, "A:play  Y:online  SEL:scan", C16(225, 232, 245), 1);
    char pg[16]; snprintf(pg, sizeof pg, "%d/%d", sel + 1, n);
    sText(250 - sTextW(pg, 1), 180, pg, C16(255, 210, 90), 1);
}

static void uiGame(int logN, float dist, int online) {
    sGrad(0, 0, 256, 192, 44, 50, 64, 22, 25, 33);
    sGrad(0, 0, 256, 22, 76, 146, 226, 30, 86, 162);
    sLogoBW(14, 11, 10);
    char nm[32]; strncpy(nm, placeName, 22); nm[22] = 0;
    char *dot = strrchr(nm, '.'); if (dot) *dot = 0;
    sTextS(30, 7, nm, WHITE16, C16(15, 40, 90), 1);
    if (online >= 0) { char ob[24]; snprintf(ob, sizeof ob, "ONLINE %d", online); sText(250 - sTextW(ob, 1), 7, ob, C16(170, 255, 170), 1); }
    else sText(188, 7, "tap logo", C16(205, 225, 255), 1);
    // health
    sText(8, 28, "Health", C16(220, 225, 235), 1);
    int hp = (int)plHealth; if (hp < 0) hp = 0; if (hp > 100) hp = 100;
    sRect(62, 27, 186, 10, C16(10, 12, 18));
    sRect(63, 28, 184, 8, C16(50, 54, 66));
    u16 hc = hp > 60 ? C16(70, 205, 70) : hp > 30 ? C16(235, 205, 40) : C16(230, 60, 50);
    sRect(63, 28, hp * 184 / 100, 8, hc);
    // camera pad
    sRRect(6, 44, 244, 56, C16(14, 16, 22));
    sRRect(8, 46, 240, 52, C16(38, 70, 120));
    sGrad(9, 47, 238, 24, 58, 100, 168, 44, 80, 136);
    sTextC(112, 52, "< CAMERA >", WHITE16, C16(20, 40, 80), 2);
    sTextC(112, 74, "drag the stylus to look", C16(205, 222, 250), C16(25, 45, 90), 1);
    char pos[40]; snprintf(pos, sizeof pos, "x %d  y %d  z %d", (int)(px / S), (int)(py / S), (int)(pz / S));
    if (cfg.coords) sTextC(112, 86, pos, C16(255, 225, 120), C16(25, 45, 90), 1);
    // zoom slider (the DS touchscreen has one touch point, so no pinch gesture)
    sRRect(220, 48, 26, 48, C16(14, 34, 78));
    sText(229, 50, "+", WHITE16, 1);
    sText(229, 86, "-", WHITE16, 1);
    sRect(232, 60, 2, 25, C16(150, 180, 230));
    float zq = (dist - 1.2f) / 3.8f; if (zq < 0) zq = 0; if (zq > 1) zq = 1;
    sRRect(226, 58 + (int)(zq * 24), 14, 6, C16(255, 210, 90));
    // output panel
    sRRect(6, 104, 244, 54, C16(10, 12, 16));
    sRect(8, 106, 240, 50, C16(22, 25, 32));
    sText(10, 106, "Output", C16(120, 175, 255), 1);
    int rows = 5, start = logN > rows ? logN - rows : 0;
    for (int i = start; i < logN; i++) sText(10, 115 + (i - start) * 8, logbuf[i], C16(215, 225, 235), 1);
    // buttons
    sBtn(6, 162, 58, 26, "MENU", 2);
    sBtn(68, 162, 80, 26, "RESPAWN", 0);
    sBtn(152, 162, 98, 26, "CHAT", online >= 0 ? 1 : 2);
}

static void uiPause(void) {
    sGrad(0, 0, 256, 192, 38, 42, 54, 20, 22, 28);
    sBtn(4, 4, 78, 26, "LEAVE", 3);
    sBtn(89, 4, 78, 26, "RESPAWN", 2);
    sBtn(174, 4, 78, 26, "RESUME", 1);
    sRect(4, 35, 248, 1, C16(90, 98, 120));
    sText(8, 38, "Settings", C16(255, 210, 90), 1);
    static const char *LB[8] = {"Camera Sensitivity", "View Distance", "Show FPS", "Show Coordinates", "Invert Camera Y", "Stud Texture", "Shadows", "Particles"};
    int tog[6] = {cfg.fps, cfg.coords, cfg.invert, cfg.studs, cfg.shadows, cfg.particles};
    for (int i = 0; i < 8; i++) {
        int y = 48 + i * 16;
        if (i & 1) sRect(4, y - 1, 248, 16, C16(30, 34, 44));
        sText(8, y + 3, LB[i], C16(225, 232, 245), 1);
        if (i < 2) {
            int v = i == 0 ? cfg.sens : cfg.view, mx = i == 0 ? 10 : 5;
            sRect(160, y + 6, 70, 3, C16(120, 132, 160));
            sRect(160, y + 6, (v - 1) * 70 / (mx - 1), 3, C16(255, 210, 90));
            sRRect(160 + (v - 1) * 70 / (mx - 1) - 3, y + 2, 7, 11, C16(255, 255, 255));
            char nb[8]; snprintf(nb, sizeof nb, "%d", i == 1 ? v * 12 : v);
            sText(238, y + 3, nb, C16(255, 225, 120), 1);
        } else {
            int on = tog[i - 2];
            sRRect(200, y + 1, 48, 13, on ? C16(40, 140, 40) : C16(95, 100, 118));
            sTextC(224, y + 4, on ? "ON" : "OFF", WHITE16, C16(15, 30, 15), 1);
        }
    }
    sText(8, 180, "START or B: resume", C16(140, 150, 175), 1);
}

// ---------------------------------------------------------------- loading ----
static void uiLoading(const char *title, const char *step, int pct) {
    static const char *TIPS[4] = {"Tip: START or the logo = menu", "Tip: drag the pad to look around", "Tip: hold A to keep jumping", "Tip: X / Y also zoom the camera"};
    sGrad(0, 0, 256, 192, 238, 245, 252, 188, 211, 238);
    sGrad(0, 0, 256, 24, 76, 146, 226, 28, 84, 160);
    sRect(0, 24, 256, 1, C16(14, 48, 100));
    sLogoBW(14, 12, 10);
    sTextS(30, 8, "DSiBlox", WHITE16, C16(15, 40, 90), 1);
    sTextC(128, 42, "Loading", C16(30, 80, 160), WHITE16, 2);
    char nm[40]; strncpy(nm, title, 30); nm[30] = 0;
    char *dot = strrchr(nm, '.'); if (dot && dot != nm) *dot = 0;
    sTextC(128, 68, nm, C16(20, 45, 95), WHITE16, 1);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    sRRect(28, 96, 200, 20, C16(60, 80, 120));
    sRect(30, 98, 196, 16, C16(255, 255, 255));
    if (pct > 0) sGrad(30, 98, pct * 196 / 100, 16, 130, 210, 255, 40, 130, 230);
    char pc[8]; snprintf(pc, sizeof pc, "%d%%", pct);
    sTextC(128, 102, pc, C16(20, 45, 95), 0, 1);
    sTextC(128, 126, step, C16(60, 80, 120), WHITE16, 1);
    unsigned h = 0; for (const char *c = title; *c; c++) h += (unsigned char)*c;
    sTextC(128, 172, TIPS[h & 3], C16(90, 110, 150), 0, 1);
}

// ------------------------------------------------------------ multiplayer ----
static void uiMPHeader(const char *title) {
    sGrad(0, 0, 256, 192, 238, 245, 252, 188, 211, 238);
    sGrad(0, 0, 256, 24, 76, 146, 226, 28, 84, 160);
    sRect(0, 24, 256, 1, C16(14, 48, 100));
    sLogoBW(14, 12, 10);
    sTextS(30, 8, title, WHITE16, C16(15, 40, 90), 1);
}
static void uiMPProgress(const char *l1, const char *l2, int pct, int spin) {
    uiMPHeader("MULTIPLAYER");
    char dots[5] = "....";
    dots[(spin / 15) % 4] = 0;
    sTextC(128, 50, "Connecting", C16(30, 80, 160), WHITE16, 2);
    sTextC(128, 76, l1, C16(20, 45, 95), WHITE16, 1);
    sTextC(128, 90, dots, C16(60, 100, 170), 0, 1);
    sTextC(128, 104, l2, C16(90, 110, 150), 0, 1);
    if (pct >= 0) {
        sRRect(28, 124, 200, 18, C16(60, 80, 120));
        sRect(30, 126, 196, 14, C16(255, 255, 255));
        if (pct > 0) sGrad(30, 126, (pct > 100 ? 100 : pct) * 196 / 100, 14, 130, 210, 255, 40, 130, 230);
    }
    sBtn(88, 160, 80, 26, "CANCEL", 2);
}
static void uiMPFail(int kind, const char *ip) {
    uiMPHeader("MULTIPLAYER");
    const u16 DK = C16(30, 45, 80), HI = C16(190, 40, 40), GR = C16(90, 105, 135);
    int y = 30;
    #define LN(col, str) do { sText(8, y, str, col, 1); y += 9; } while (0)
    if (kind == 2) {
        sText(8, y, "No DSiBlox server found.", HI, 1); y += 11;
        LN(DK, "1. On a PC/phone on the SAME");
        LN(DK, "   Wi-Fi, run this command:");
        sRect(8, y - 1, 240, 10, C16(30, 36, 50)); sText(12, y, "python dsiblox_server.py", C16(130, 255, 150), 1); y += 11;
        LN(GR, "   (Mac/Linux: python3)");
        LN(DK, "2. No Python? Install it:");
        LN(GR, "   PC/Mac: python.org");
        LN(GR, "   Android: Termux app");
        LN(GR, "   iPhone: a-Shell app");
        LN(DK, "3. Server running? Check:");
        LN(GR, " - same Wi-Fi (not Guest)");
        LN(GR, " - Python allowed by firewall");
        LN(GR, " - or ENTER IP: type the IP");
        LN(GR, "   the server prints");
    } else if (kind == 1) {
        sText(8, y, "Could not connect to Wi-Fi.", HI, 1); y += 12;
        LN(DK, "DSiBlox uses the Wi-Fi saved");
        LN(DK, "in your DS: set up a network");
        LN(DK, "in System Settings (DSi) or");
        LN(DK, "the old DS Wi-Fi settings.");
        y += 6;
        LN(GR, "Tip: use a 2.4GHz network.");
        LN(GR, "Old DS mode: open or WEP only.");
        y += 6;
        LN(DK, "melonDS: needs a real DS");
        LN(DK, "firmware with Wi-Fi settings");
        LN(DK, "saved in it.");
    } else if (kind == 3) {
        sText(8, y, "Found Wi-Fi, but no server.", HI, 1); y += 12;
        char b[40]; snprintf(b, sizeof b, "Could not reach %s", ip);
        LN(DK, b);
        y += 4;
        LN(DK, "- Is the server still running?");
        LN(DK, "  python dsiblox_server.py");
        LN(DK, "- Same Wi-Fi network?");
        LN(DK, "- Firewall: allow Python /");
        LN(DK, "  ports 7777 TCP, 7778 UDP");
        LN(DK, "- Wrong IP? tap ENTER IP");
    } else if (kind == 4) {
        sText(8, y, "This server is full.", HI, 1); y += 12;
        LN(DK, "Up to 8 players can join.");
        LN(DK, "Try again in a moment.");
    } else if (kind == 5) {
        sText(8, y, "Place download failed.", HI, 1); y += 12;
        LN(DK, "The place may be too big for");
        LN(DK, "the DS (max 1.5 MB) or the");
        LN(DK, "connection dropped.");
        LN(DK, "Try again, or host a smaller");
        LN(DK, "place with --place.");
    } else {
        sText(8, y, "Multiplayer not available.", HI, 1); y += 12;
        LN(DK, "This build has no Wi-Fi code.");
        LN(DK, "Rebuild from GitHub with the");
        LN(DK, "updated Makefile + build.yml.");
    }
    #undef LN
    sBtn(4, 164, 78, 24, "RETRY", 0);
    if (kind == 2 || kind == 3) sBtn(89, 164, 78, 24, "ENTER IP", 1);
    sBtn(174, 164, 78, 24, "BACK", 2);
}

// ---------------------------------------------------------- on-screen keyboard ----
typedef struct { int x, y, w, code; char lab[6]; } Key;
static Key kbKeys[64]; static int nkb;
static void kbAdd(int x, int y, int w, int code, const char *lab) {
    if (nkb >= 64) return;
    kbKeys[nkb].x = x; kbKeys[nkb].y = y; kbKeys[nkb].w = w; kbKeys[nkb].code = code;
    strncpy(kbKeys[nkb].lab, lab, 5); kbKeys[nkb].lab[5] = 0; nkb++;
}
static void kbBuild(void) {
    const char *R[3] = {"1234567890", "qwertyuiop", "asdfghjkl."};
    nkb = 0;
    for (int r = 0; r < 3; r++)
        for (int i = 0; i < 10; i++) { char l[2] = {R[r][i], 0}; kbAdd(8 + i * 24, 100 + r * 18, 24, R[r][i], l); }
    kbAdd(8, 154, 36, 1, "SHF");
    const char *z = "zxcvbnm";
    for (int i = 0; i < 7; i++) { char l[2] = {z[i], 0}; kbAdd(44 + i * 24, 154, 24, z[i], l); }
    kbAdd(212, 154, 36, 8, "DEL");
    kbAdd(8, 172, 24, ',', ","); kbAdd(32, 172, 24, '!', "!");
    kbAdd(56, 172, 96, ' ', "SPACE"); kbAdd(152, 172, 24, '?', "?"); kbAdd(176, 172, 72, 13, "ENTER");
}
// returns the typed character, 8 = delete, 13 = enter, 1 = shift, 0 = nothing
static int kbAt(int tx, int ty, int shift) {
    for (int i = 0; i < nkb; i++) {
        Key *k = &kbKeys[i];
        if (tx >= k->x && tx < k->x + k->w - 1 && ty >= k->y && ty < k->y + 17) {
            int c = k->code;
            if (shift && c >= 'a' && c <= 'z') c -= 32;
            return c;
        }
    }
    return 0;
}
static void uiKeys(int shift, int hot, int ipMode) {
    sRect(0, 97, 256, 95, C16(40, 46, 60));
    for (int i = 0; i < nkb; i++) {
        Key *k = &kbKeys[i];
        int c = k->code, special = c < 32;
        int dim = ipMode && !special && !(c >= '0' && c <= '9') && c != '.' && c != ' ';
        int on = (hot && hot == (shift && c >= 'a' && c <= 'z' ? c - 32 : c)) || (c == 1 && shift);
        u16 border = C16(20, 24, 34);
        sRRect(k->x, k->y, k->w - 1, 17, border);
        if (on) sRect(k->x + 1, k->y + 1, k->w - 3, 15, C16(255, 210, 90));
        else if (dim) sRect(k->x + 1, k->y + 1, k->w - 3, 15, C16(60, 66, 80));
        else sGrad(k->x + 1, k->y + 1, k->w - 3, 15, special ? 150 : 215, special ? 160 : 222, special ? 190 : 235, special ? 95 : 160, special ? 105 : 170, special ? 135 : 190);
        char l[6]; strncpy(l, k->lab, 5); l[5] = 0;
        if (shift && l[1] == 0 && l[0] >= 'a' && l[0] <= 'z') l[0] -= 32;
        sTextC(k->x + (k->w - 1) / 2, k->y + 5, l, dim ? C16(110, 116, 130) : C16(20, 26, 40), 0, 1);
    }
}
static void uiChat(const char *input, int shift, int hot, int blink, const char *where, int online) {
    sGrad(0, 0, 256, 97, 28, 32, 42, 18, 20, 28);
    sGrad(0, 0, 256, 15, 76, 146, 226, 30, 86, 162);
    char t[40]; snprintf(t, sizeof t, "CHAT  %d online", online); (void)where;
    sTextS(6, 4, t, WHITE16, C16(15, 40, 90), 1);
    sText(190, 4, "B: close", C16(205, 225, 255), 1);
    // newest messages at the bottom, each wrapped at 31 characters
    int lines = 0; char ln[8][34]; u16 lc[8]; int n = 0;
    for (int m = nchat - 1; m >= 0 && lines < 7; m--) {
        char full[96]; snprintf(full, sizeof full, "%s%s%s", chatLog[m].who[0] == '*' ? "" : chatLog[m].who, chatLog[m].who[0] == '*' ? "" : ": ", chatLog[m].text);
        int len = (int)strlen(full), rows = len > 31 ? 2 : 1;
        if (lines + rows > 7) break;
        for (int r = rows - 1; r >= 0; r--) { strncpy(ln[n], full + r * 31, 31); ln[n][31] = 0; lc[n] = chatLog[m].who[0] == '*' ? C16(255, 215, 120) : WHITE16; n++; }
        lines += rows;
    }
    for (int i = 0; i < n; i++) sText(4, 17 + (6 - i) * 8 + 0, ln[i], lc[i], 1);
    sRRect(4, 76, 248, 18, C16(10, 12, 18));
    sRect(6, 78, 244, 14, C16(250, 252, 255));
    int len = (int)strlen(input);
    const char *shown = len > 28 ? input + (len - 28) : input;
    sText(8, 81, shown, C16(20, 26, 40), 1);
    if (blink) sRect(8 + (int)strlen(shown) * 8, 80, 2, 10, C16(60, 100, 200));
    char cn[8]; snprintf(cn, sizeof cn, "%d", len); sText(250 - sTextW(cn, 1), 81, cn, C16(150, 158, 175), 1);
    uiKeys(shift, hot, 0);
}
static void uiIPEntry(const char *input, int hot, int blink) {
    uiMPHeader("ENTER SERVER IP");
    sBtn(196, 3, 56, 18, "BACK", 2);
    sTextC(128, 36, "Type the IP your server shows", C16(30, 45, 80), 0, 1);
    sTextC(128, 47, "(example: 192.168.1.23)", C16(110, 125, 155), 0, 1);
    sRRect(24, 62, 208, 26, C16(40, 70, 130));
    sRect(26, 64, 204, 22, WHITE16);
    sTextC(128, 70, input, C16(20, 26, 40), 0, 2);
    if (blink) sRect(128 + (int)strlen(input) * 8 + 1, 67, 2, 16, C16(60, 100, 200));
    uiKeys(0, hot, 1);
}

// ======================= multiplayer client =======================
// Runs on the DS with dswifi sockets (HAVE_DSWIFI) and on a PC with plain sockets (HOST_TEST, used for testing).
#if defined(HAVE_DSWIFI) || defined(HOST_TEST)
#define NET_REAL 1
#else
#define NET_REAL 0
#define closesocket(s) ((void)(s))
#endif
#define NET_PORT  7777
#define DISC_PORT 7778
#define MAXRP     8

enum { MP_OFF = 0, MP_WIFI, MP_FIND, MP_CONNECT, MP_PLACE, MP_READY, MP_ON, MP_FAIL };
enum { F_NONE = 0, F_WIFI, F_NOSERVER, F_CONNECT, F_FULL, F_PLACE, F_DROPPED, F_NOLIB };

typedef struct {
    u8 used; int id; char name[16];
    float x, y, z, tx, ty, tz, yaw, tyaw, walk, swing;
    int st, fresh; u16 col[6];
} RemotePlayer;

static RemotePlayer rp[MAXRP];
static int  mpStage, mpFail, mpTick, mpLost, mpDirty;
static char mpMsg[64], mpMsg2[64];
static int  mpPct = -1;
static char srvIP[24], savedIP[24], srvName[32], myName[16] = "Player";
static int  srvPort = NET_PORT, srvPlayers, srvMax, myId;
static int  sockT = -1, sockU = -1;
static char inb[4096]; static int inl;
static char outb[1024]; static int outl;
static int  welcomed, infoGot, rawMode, placeAsked, discTries, wifiUp, wifiT0, pingT;
static char placeNm[48]; static int placeSz, placeGot;
static char *placeBuf;

static const u16 SHIRT[8] = {RGB15(24, 4, 4), RGB15(4, 20, 6), RGB15(25, 16, 2), RGB15(18, 5, 24), RGB15(2, 22, 24), RGB15(28, 8, 18), RGB15(26, 26, 5), RGB15(12, 12, 12)};
static const u16 PANTS[4] = {RGB15(3, 6, 14), RGB15(4, 4, 4), RGB15(14, 8, 3), RGB15(9, 18, 9)};

static int chatSeq;
static void chatAdd(const char *who, const char *text) {
    chatSeq++;
    if (nchat == 8) { memmove(&chatLog[0], &chatLog[1], sizeof(ChatMsg) * 7); nchat--; }
    strncpy(chatLog[nchat].who, who, 15); chatLog[nchat].who[15] = 0;
    strncpy(chatLog[nchat].text, text, 63); chatLog[nchat].text[63] = 0;
    chatLog[nchat].age = 0;
    nchat++;
}

// ---- remote players ----
static RemotePlayer *rpFind(int id) { for (int i = 0; i < MAXRP; i++) if (rp[i].used && rp[i].id == id) return &rp[i]; return NULL; }
static void rpAdd(int id, const char *name) {
    if (rpFind(id)) return;
    for (int i = 0; i < MAXRP; i++)
        if (!rp[i].used) {
            memset(&rp[i], 0, sizeof rp[i]);
            rp[i].used = 1; rp[i].id = id;
            strncpy(rp[i].name, name, 15); rp[i].name[15] = 0;
            u16 skin = (id % 3 == 0) ? RGB15(30, 25, 6) : (id % 3 == 1) ? RGB15(24, 17, 9) : RGB15(31, 22, 15);
            rp[i].col[0] = rp[i].col[2] = rp[i].col[3] = skin;
            rp[i].col[1] = SHIRT[id % 8];
            rp[i].col[4] = rp[i].col[5] = PANTS[(id / 2) % 4];
            return;
        }
}
static void rpRemove(int id) { RemotePlayer *r = rpFind(id); if (r) r->used = 0; }
static int rpCount(void) { int n = 0; for (int i = 0; i < MAXRP; i++) if (rp[i].used) n++; return n; }
static void rpUpdate(void) {
    for (int i = 0; i < MAXRP; i++) {
        RemotePlayer *r = &rp[i];
        if (!r->used) continue;
        float dx = r->tx - r->x, dz = r->tz - r->z;
        r->x += dx * 0.35f; r->y += (r->ty - r->y) * 0.35f; r->z += dz * 0.35f;
        float dy = r->tyaw - r->yaw; while (dy > 180) dy -= 360; while (dy < -180) dy += 360;
        r->yaw += dy * 0.3f;
        int moving = (r->st == 1) && (fabsf(dx) + fabsf(dz) > 0.004f || r->st == 1);
        r->swing += ((moving ? 1.0f : 0.0f) - r->swing) * 0.25f;
        r->walk += 0.32f * r->swing;
    }
}

// ---- line protocol ----
static char *tok(char **p) {
    char *s = *p; while (*s == ' ') s++;
    if (!*s) { *p = s; return NULL; }
    char *e = s; while (*e && *e != ' ') e++;
    if (*e) *e++ = 0;
    *p = e; return s;
}
static int tint(char **p) { char *t = tok(p); return t ? atoi(t) : 0; }
static void netClose(void);
static void mpFailTo(int kind);

static void netHandleLine(char *ln) {
    char *p = ln; char *cmd = tok(&p);
    if (!cmd) return;
    if (!strcmp(cmd, "S")) {
        int id = tint(&p); RemotePlayer *r = rpFind(id);
        if (!r) return;
        float x = tint(&p) / 10.0f * S, y = tint(&p) / 10.0f * S, z = tint(&p) / 10.0f * S;
        r->tyaw = (float)tint(&p); r->st = tint(&p);
        r->tx = x; r->ty = y; r->tz = z;
        if (!r->fresh) { r->x = x; r->y = y; r->z = z; r->yaw = r->tyaw; r->fresh = 1; }
    } else if (!strcmp(cmd, "J")) {
        int id = tint(&p); char *n = tok(&p);
        if (n) rpAdd(id, n);
    } else if (!strcmp(cmd, "Q")) {
        rpRemove(tint(&p));
    } else if (!strcmp(cmd, "C")) {
        tint(&p); char *who = tok(&p);
        while (*p == ' ') p++;
        if (who && *p) chatAdd(who, p);
    } else if (!strcmp(cmd, "SYS")) {
        while (*p == ' ') p++;
        if (*p) chatAdd("*", p);
    } else if (!strcmp(cmd, "WELCOME")) {
        myId = tint(&p); tint(&p);
        while (*p == ' ') p++;
        strncpy(srvName, p, 31); srvName[31] = 0;
        welcomed = 1;
    } else if (!strcmp(cmd, "PLACEINFO")) {
        char *n = tok(&p);
        strncpy(placeNm, n ? n : "NONE", 47); placeNm[47] = 0;
        placeSz = tint(&p); infoGot = 1;
    } else if (!strcmp(cmd, "PLACE")) {
        char *n = tok(&p); int size = tint(&p);
        (void)n;
        if (size <= 0) { placeSz = 0; placeGot = 0; rawMode = 0; }
        else {
            free(placeBuf); placeBuf = (char *)malloc(size + 1);
            if (!placeBuf) { mpFailTo(F_PLACE); return; }
            placeSz = size; placeGot = 0; rawMode = 1;
        }
    } else if (!strcmp(cmd, "ERR")) {
        if (strstr(p, "full")) mpFailTo(F_FULL); else mpFailTo(F_CONNECT);
    }
}
static void netProcess(void) {
    for (;;) {
        if (rawMode) {
            int need = placeSz - placeGot, take = inl < need ? inl : need;
            if (take > 0 && placeBuf) { memcpy(placeBuf + placeGot, inb, take); placeGot += take; memmove(inb, inb + take, inl - take); inl -= take; }
            if (placeGot >= placeSz) rawMode = 0; else break;
            continue;
        }
        char *nl = (char *)memchr(inb, '\n', inl);
        if (!nl) { if (inl >= (int)sizeof inb - 1) inl = 0; break; }
        *nl = 0;
        char line[256]; strncpy(line, inb, 255); line[255] = 0;
        int used = (int)(nl - inb) + 1; memmove(inb, inb + used, inl - used); inl -= used;
        netHandleLine(line);
    }
}

// ---- sockets ----
static int wouldBlock(int e) { return e == EWOULDBLOCK || e == EAGAIN || e == ENOTCONN || e == EINPROGRESS || e == EALREADY || e == EINTR; }
static void netClose(void) {
    if (sockT >= 0) { closesocket(sockT); sockT = -1; }
    if (sockU >= 0) { closesocket(sockU); sockU = -1; }
    inl = outl = 0; welcomed = infoGot = rawMode = 0;
}
static void mpFailTo(int kind) { netClose(); mpFail = kind; mpStage = MP_FAIL; mpDirty = 1; }
static void netSendLine(const char *s) {
    int n = (int)strlen(s);
    if (outl + n + 1 > (int)sizeof outb) return;
    memcpy(outb + outl, s, n); outl += n; outb[outl++] = '\n';
}
#if NET_REAL
static int netFlush(void) {
    if (sockT < 0 || outl == 0) return 0;
    int n = send(sockT, outb, outl, 0);
    if (n > 0) { memmove(outb, outb + n, outl - n); outl -= n; return 0; }
    if (n < 0 && !wouldBlock(errno)) return -1;
    return 0;
}
static int netPump(void) {      // 0 = fine, -1 = connection closed / failed
    if (sockT < 0) return -1;
    for (int k = 0; k < 10; k++) {
        int room = (int)sizeof inb - inl;
        if (room < 64) { netProcess(); room = (int)sizeof inb - inl; if (room < 64) return 0; }
        int n = recv(sockT, inb + inl, room, 0);
        if (n > 0) { inl += n; netProcess(); continue; }
        if (n == 0) return -1;
        if (wouldBlock(errno)) return 0;
        return -1;
    }
    return 0;
}
static void setNB(int s) { unsigned long nb = 1; ioctl(s, FIONBIO, &nb); }
#else
static int netFlush(void) { return 0; }
static int netPump(void) { return -1; }
#endif
static void ipStr(unsigned long addr, char *out) {
    const unsigned char *b = (const unsigned char *)&addr;
    snprintf(out, 24, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
}
static void saveServerIP(void) { FILE *f = fopen("/DSiBlox/server.txt", "wb"); if (f) { fwrite(savedIP, 1, strlen(savedIP), f); fclose(f); } }
static void loadServerIP(void) {
    FILE *f = fopen("/DSiBlox/server.txt", "rb");
    if (!f) return;
    size_t n = fread(savedIP, 1, sizeof savedIP - 1, f); savedIP[n] = 0; fclose(f);
    for (char *c = savedIP; *c; c++) if (!(isdigit((unsigned char)*c) || *c == '.')) { *c = 0; break; }
}
static void cachePath(char *out, int n) {
    char nm[48]; strncpy(nm, placeNm, 47); nm[47] = 0;
    for (char *c = nm; *c; c++) if (*c == '/' || *c == '\\' || *c == ':') *c = '_';
    snprintf(out, n, "/DSiBlox/net_%s", nm);
}

static void mpSet(const char *a, const char *b, int pct) {
    strncpy(mpMsg, a, 63); mpMsg[63] = 0; strncpy(mpMsg2, b, 63); mpMsg2[63] = 0; mpPct = pct; mpDirty = 1;
}
static void mpLeave(void) {
    netClose(); memset(rp, 0, sizeof rp);
    free(placeBuf); placeBuf = NULL; placeSz = placeGot = 0;
    mpStage = MP_OFF; mpFail = F_NONE; mpLost = 0;
}
static void mpStart(void) {
    mpLeave();
    mpTick = 0; discTries = 0; mpStage = MP_WIFI; mpFail = F_NONE;
    mpSet("Starting Wi-Fi...", "", -1);
}
static void mpStartConnect(const char *ip) {     // used by ENTER IP
    netClose();
    strncpy(srvIP, ip, 23); srvIP[23] = 0; srvPort = NET_PORT; srvName[0] = 0;
    mpTick = 0; mpStage = MP_CONNECT; mpFail = F_NONE;
    mpSet("Connecting to server...", srvIP, -1);
}
static void mpSendState(float x, float y, float z, float yaw, int st) {
    if (mpStage != MP_ON || outl > 700) return;
    char b[96]; snprintf(b, sizeof b, "S %d %d %d %d %d", (int)(x / S * 10), (int)(y / S * 10), (int)(z / S * 10), (int)yaw, st);
    netSendLine(b);
}
static void mpSendChat(const char *text) {
    if (mpStage != MP_ON || !text[0]) return;
    char b[96]; snprintf(b, sizeof b, "C %.60s", text);
    netSendLine(b);
}

#if defined(HAVE_DSWIFI) || defined(HOST_TEST)
// Call once per frame while mpStage != MP_OFF.  Advances: WIFI -> FIND -> CONNECT -> PLACE -> READY -> ON
static void mpStep(void) {
    mpTick++;
    switch (mpStage) {
    case MP_WIFI: {
#ifdef HOST_TEST
        mpStage = MP_FIND; mpTick = 0; mpSet("Looking for a server...", "", -1);
#else
        if (wifiUp && Wifi_AssocStatus() == ASSOCSTATUS_ASSOCIATED) { mpStage = MP_FIND; mpTick = 0; mpSet("Looking for a server...", "", -1); break; }
        if (!wifiUp) {
            if (mpTick == 1) { mpSet("Starting Wi-Fi...", "(this can take a few seconds)", -1); break; }
            if (!Wifi_InitDefault(INIT_ONLY)) { mpFailTo(F_WIFI); break; }
            wifiUp = 1; Wifi_AutoConnect(); wifiT0 = mpTick; break;
        }
        int a = Wifi_AssocStatus();
        if (a == ASSOCSTATUS_DISCONNECTED && mpTick - wifiT0 > 60 * 3) { mpFailTo(F_WIFI); break; }
        if (mpTick - wifiT0 > 60 * 25) { mpFailTo(F_WIFI); break; }
        if (a == ASSOCSTATUS_SEARCHING) mpSet("Searching for your Wi-Fi...", "using the Wi-Fi saved in your DS", -1);
        else if (a == ASSOCSTATUS_ASSOCIATING) mpSet("Connecting to Wi-Fi...", "", -1);
        else if (a == ASSOCSTATUS_ACQUIRINGDHCP) mpSet("Getting an IP address...", "", -1);
#endif
        break;
    }
    case MP_FIND: {
        if (mpTick == 1) {
            sockU = socket(AF_INET, SOCK_DGRAM, 0);
            if (sockU >= 0) setNB(sockU);
            discTries = 0;
        }
        if (sockU >= 0 && (mpTick % 50) == 1 && discTries < 4) {
            discTries++;
            struct sockaddr_in sa; memset(&sa, 0, sizeof sa);
            sa.sin_family = AF_INET; sa.sin_port = htons(DISC_PORT);
#ifdef HOST_TEST
            sa.sin_addr.s_addr = inet_addr("127.0.0.1");
            sendto(sockU, "DSIBLOX?", 8, 0, (struct sockaddr *)&sa, sizeof sa);
#else
            sa.sin_addr.s_addr = htonl(INADDR_BROADCAST);
            sendto(sockU, "DSIBLOX?", 8, 0, (struct sockaddr *)&sa, sizeof sa);
            struct in_addr gw, mask, d1, d2;
            struct in_addr ip = Wifi_GetIPInfo(&gw, &mask, &d1, &d2);
            if (mask.s_addr) {
                sa.sin_addr.s_addr = ip.s_addr | ~mask.s_addr;
                sendto(sockU, "DSIBLOX?", 8, 0, (struct sockaddr *)&sa, sizeof sa);
            }
#endif
            char tries[40]; snprintf(tries, sizeof tries, "searching... (%d/4)", discTries);
            mpSet("Looking for a server...", tries, -1);
        }
        if (sockU >= 0) {
            char buf[160]; struct sockaddr_in from; socklen_t fl = sizeof from;
            int n = (int)recvfrom(sockU, buf, sizeof buf - 1, 0, (struct sockaddr *)&from, &fl);
            if (n > 8) {
                buf[n] = 0;
                if (!strncmp(buf, "DSIBLOX!", 8)) {
                    char *p = buf + 8;
                    srvPort = tint(&p); srvPlayers = tint(&p); srvMax = tint(&p);
                    while (*p == ' ') p++;
                    strncpy(srvName, p, 31); srvName[31] = 0;
                    ipStr(from.sin_addr.s_addr, srvIP);
                    closesocket(sockU); sockU = -1;
                    mpStage = MP_CONNECT; mpTick = 0;
                    mpSet("Server found!", srvName, -1);
                    break;
                }
            }
        }
        if (mpTick > 50 * 4 + 40) {
            if (sockU >= 0) { closesocket(sockU); sockU = -1; }
            if (savedIP[0]) { strncpy(srvIP, savedIP, 23); srvIP[23] = 0; srvPort = NET_PORT; srvName[0] = 0; mpStage = MP_CONNECT; mpTick = 0; mpSet("Trying the last server...", srvIP, -1); }
            else mpFailTo(F_NOSERVER);
        }
        break;
    }
    case MP_CONNECT: {
        if (mpTick == 1) {
            netClose();
            sockT = socket(AF_INET, SOCK_STREAM, 0);
            if (sockT < 0) { mpFailTo(F_CONNECT); break; }
            setNB(sockT);
            struct sockaddr_in sa; memset(&sa, 0, sizeof sa);
            sa.sin_family = AF_INET; sa.sin_port = htons(srvPort); sa.sin_addr.s_addr = inet_addr(srvIP);
            int r = connect(sockT, (struct sockaddr *)&sa, sizeof sa);
            if (r < 0 && !wouldBlock(errno)) { mpFailTo(F_CONNECT); break; }
            char hello[48]; snprintf(hello, sizeof hello, "HELLO %s 1", myName);
            netSendLine(hello);
            mpSet("Connecting to server...", srvIP, -1);
        }
        if (netFlush() < 0) { mpFailTo(F_CONNECT); break; }
        if (netPump() < 0 && !welcomed) { if (mpStage == MP_CONNECT) mpFailTo(F_CONNECT); break; }
        if (mpStage != MP_CONNECT) break;
        if (welcomed && infoGot) {
            strncpy(savedIP, srvIP, 23); savedIP[23] = 0; saveServerIP();
            mpStage = MP_PLACE; mpTick = 0; placeAsked = 0; placeGot = 0;
        } else if (mpTick > 60 * 9) mpFailTo(F_CONNECT);
        break;
    }
    case MP_PLACE: {
        if (!placeAsked) {
            placeAsked = 1;
            if (placeSz <= 0 || !strcmp(placeNm, "NONE")) { placeSz = 0; mpStage = MP_READY; break; }
            if (placeSz > MAXREAD) { mpSet("Place is too big", "", -1); mpFailTo(F_PLACE); break; }
            char path[96]; cachePath(path, sizeof path);
            FILE *f = fopen(path, "rb");
            if (f) {
                fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
                if (sz == placeSz) {
                    free(placeBuf); placeBuf = (char *)malloc(placeSz + 1);
                    if (placeBuf && (int)fread(placeBuf, 1, placeSz, f) == placeSz) { fclose(f); placeGot = placeSz; mpStage = MP_READY; break; }
                }
                fclose(f);
            }
            netSendLine("PLACE?");
            mpSet("Downloading place...", placeNm, 0);
        }
        if (netFlush() < 0) { mpFailTo(F_PLACE); break; }
        static int lastGot, stall;
        if (mpTick == 1) { lastGot = 0; stall = 0; }
        if (netPump() < 0 && placeGot < placeSz) { if (mpStage == MP_PLACE) mpFailTo(F_PLACE); break; }
        if (mpStage != MP_PLACE) break;
        if (placeSz > 0) {
            char s[96]; snprintf(s, sizeof s, "%d / %d KB   %s", placeGot / 1024, placeSz / 1024, placeNm);
            mpSet("Downloading place...", s, placeGot * 100 / placeSz);
        }
        if (placeGot != lastGot) { lastGot = placeGot; stall = 0; } else if (++stall > 60 * 15) { mpFailTo(F_PLACE); break; }
        if (placeSz > 0 && placeGot >= placeSz) {
            char path[96]; cachePath(path, sizeof path);
            FILE *f = fopen(path, "wb"); if (f) { fwrite(placeBuf, 1, placeSz, f); fclose(f); }
            mpStage = MP_READY;
        }
        break;
    }
    case MP_ON: {
        if (netFlush() < 0 || netPump() < 0) {
            netClose(); mpStage = MP_OFF; mpLost = 1; memset(rp, 0, sizeof rp);
            chatAdd("*", "Lost connection to the server.");
            break;
        }
        if (++pingT > 60 * 8) { pingT = 0; netSendLine("PING"); }
        rpUpdate();
        break;
    }
    default: break;
    }
}
#else
static void mpStep(void) {
    if (mpStage == MP_WIFI || mpStage == MP_FIND || mpStage == MP_CONNECT) mpFailTo(F_NOLIB);
}
#endif


// -------------------------------------------------------------- textures ----
static u16 tex_stud[256];
static int texStud;

static void initTextures(void) {
    vramSetBankA(VRAM_A_TEXTURE);
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            float dx = x - 7.5f, dy = y - 7.5f, d = dx * dx + dy * dy;
            int v = 26;
            if (d < 30.0f) v = 31;
            if (d < 30.0f && d > 17.0f) v = 21;
            tex_stud[y * 16 + x] = RGB15(v, v, v) | 0x8000;
        }
    glGenTextures(1, &texStud);  glBindTexture(0, texStud);
    glTexImage2D(0, 0, GL_RGBA, TEXTURE_SIZE_16, TEXTURE_SIZE_16, 0, TEXGEN_TEXCOORD | GL_TEXTURE_WRAP_S | GL_TEXTURE_WRAP_T, tex_stud);
    glBindTexture(0, 0);
}

// ---------------------------------------------------------------- world ----
static const struct { u16 id; u8 r, g, b; } BRICK[] = {
    {1,242,243,243},{5,215,197,154},{9,232,186,200},{11,128,187,219},{18,204,142,105},{21,196,40,28},{23,13,105,172},
    {24,245,205,48},{26,27,42,53},{28,40,127,71},{37,75,151,75},{38,160,95,53},{45,180,210,228},{101,218,134,122},
    {102,110,153,202},{104,107,50,124},{105,226,155,64},{106,218,133,65},{119,164,189,71},{125,234,184,146},
    {135,116,134,157},{141,39,70,45},{151,120,144,130},{192,105,64,40},{194,163,162,165},{199,99,95,98},
    {217,124,92,70},{226,253,234,140},{268,52,43,117},{1001,248,248,248},{1002,205,205,205},{1003,17,17,17},
    {1004,255,0,0},{1005,255,175,0},{1006,180,128,255},{1007,163,75,75},{1008,193,190,66},{1009,255,255,0},
    {1010,0,0,255},{1011,0,32,96},{1012,33,84,185},{1013,4,175,236},{1014,170,85,0},{1015,170,0,170},
    {1016,255,102,204},{1017,255,175,0},{1018,18,238,212},{1019,0,255,255},{1020,0,255,0},{1021,58,125,21},
    {1022,127,142,100},{1023,140,91,159},{1024,175,221,255},{1025,255,201,201},{1026,177,167,255},
    {1027,159,243,233},{1028,204,255,204},{1029,255,255,204},{1030,255,204,153},{1031,98,37,209},{1032,255,0,191},
};
static int brickColor(int id, u16 *out) {
    for (unsigned i = 0; i < sizeof BRICK / sizeof BRICK[0]; i++)
        if (BRICK[i].id == id) { *out = RGB15(BRICK[i].r >> 3, BRICK[i].g >> 3, BRICK[i].b >> 3); return 1; }
    return 0;
}

static void partFinalize(Part *p) {
    const float *r = p->rot;
    float a[9]; for (int i = 0; i < 9; i++) a[i] = fabsf(r[i]);
    p->hx = a[0] * p->lhx + a[1] * p->lhy + a[2] * p->lhz;
    p->hy = a[3] * p->lhx + a[4] * p->lhy + a[5] * p->lhz;
    p->hz = a[6] * p->lhx + a[7] * p->lhy + a[8] * p->lhz;
    int perm = 1;
    for (int row = 0; row < 3; row++) {
        int big = 0, clean = 1;
        for (int c = 0; c < 3; c++) { float v = a[row * 3 + c]; if (v > 0.99f) big++; else if (v > 0.05f) clean = 0; }
        if (big != 1 || !clean) perm = 0;
    }
    int ident = r[0] > 0.99f && r[4] > 0.99f && r[8] > 0.99f;
    p->rotated = ident ? 0 : ((perm && (p->shape == SH_BLOCK || p->shape == SH_BALL)) ? 0 : 1);
    p->yawonly = fabsf(r[4]) > 0.99f;
    p->rs = r[2]; p->rc = r[0];
}

static int addPart(float x, float y, float z, float sx, float sy, float sz, u16 col) {
    if (nparts >= MAXP) return -1;
    Part *p = &parts[nparts];
    memset(p, 0, sizeof *p);
    p->x = x * S; p->y = y * S; p->z = z * S;
    p->lhx = sx * S * 0.5f; p->lhy = sy * S * 0.5f; p->lhz = sz * S * 0.5f;
    p->rot[0] = p->rot[4] = p->rot[8] = 1;
    p->col = col; p->solid = 1; p->vis = 1; p->anchored = 1; p->stud = 1;
    strcpy(p->name, "Part");
    partFinalize(p);
    return nparts++;
}

static void freeScripts(void) {
    for (int i = 0; i < nscripts; i++) free(scripts[i].src);
    nscripts = 0;
}

static void setTime(float h) {
    float d = sinf((h - 6.0f) * 0.2618f); if (d < 0) d = 0;
    float dusk = (d > 0 && d < 0.4f) ? (0.4f - d) / 0.4f : 0;
    int r = (int)(1 + 11 * d + 16 * dusk), g = (int)(2 + 20 * d + 6 * dusk), b = (int)(8 + 23 * d);
    skyR = r > 31 ? 31 : r; skyG = g > 31 ? 31 : g; skyB = b > 31 ? 31 : b;
    ambient = (int)(7 + 9 * d);
}

static void defaultWorld(void) {
    nparts = 0; nemit = 0; nmodels = 1;
    int b = addPart(0, -2, 0, 512, 4, 512, RGB15(10, 20, 8)); if (b >= 0) strcpy(parts[b].name, "Baseplate");
    for (int i = 0; i < 8; i++) addPart(14 + i * 4, 1 + i * 2, 0, 4, 2 + i * 4, 8, RGB15(20 - i, 8 + i * 2, 25));
    addPart(-20, 3, 10, 10, 6, 10, RGB15(31, 12, 6));
    addPart(-20, 9, 10, 4, 6, 4, RGB15(31, 25, 4));
    int l = addPart(0, 0.5f, -14, 12, 1, 6, RGB15(31, 4, 2));
    if (l >= 0) { strcpy(parts[l].name, "Lava"); parts[l].stud = 0; }
    int ba = addPart(-9, 3, -8, 6, 6, 6, RGB15(5, 20, 31)); if (ba >= 0) parts[ba].shape = SH_BALL;
    int cy = addPart(8, 3, -8, 5, 6, 5, RGB15(31, 25, 4)); if (cy >= 0) { parts[cy].shape = SH_CYL; partFinalize(&parts[cy]); }
    int w = addPart(-6, 1.5f, 14, 8, 3, 10, RGB15(25, 12, 25));
    if (w >= 0) { parts[w].shape = SH_WEDGE; partFinalize(&parts[w]); }
    int st = addPart(10, 0.5f, 12, 4, 1, 4, RGB15(31, 18, 4)); if (st >= 0) { strcpy(parts[st].name, "Seat"); parts[st].seat = 1; }
    int fb = addPart(26, 1.5f, -4, 2, 3, 2, RGB15(10, 10, 10)); if (fb >= 0) { strcpy(parts[fb].name, "Torch"); emit[nemit].part = fb; emit[nemit++].kind = 1; }
    spawnX = 0; spawnY = 5 * S; spawnZ = 0;
    setTime(14);
    if (nscripts < MAXS) {
        const char *d =
            "local lava = workspace.Lava\n"
            "lava.Touched:Connect(function(hit)\n"
            "  local h = hit.Parent:FindFirstChild('Humanoid')\n"
            "  if h then print('Ouch! lava'); h.Health = 0 end\n"
            "end)\n"
            "local m = Instance.new('Hint', workspace)\n"
            "m.Text = 'Welcome to Roroblox! Avoid the lava.'\n"
            "local t = 0\n"
            "while true do\n"
            "  t = t + 1\n"
            "  lava.Color = Color3.fromRGB(255, 60 + (t % 4) * 30, 0)\n"
            "  wait(0.3)\n"
            "end\n";
        scripts[nscripts].src = strdup(d); scripts[nscripts].part = -1; scripts[nscripts].model = 0; nscripts++;
    }
}

static int isPlace(const char *n) {
    const char *d = strrchr(n, '.');
    if (!d) return 0;
    char e[8]; int i = 0;
    for (d++; *d && i < 7; d++) e[i++] = tolower((unsigned char)*d);
    e[i] = 0;
    return !strcmp(e, "rbxl") || !strcmp(e, "rbxlx");
}

static void scanFiles(void) {
    nfiles = 0;
    mkdir("/DSiBlox", 0777);
    for (int di = 0; di < 2; di++) {
        DIR *d = opendir(DIRS[di]);
        if (!d) continue;
        struct dirent *e;
        while ((e = readdir(d)) && nfiles < MAXF) {
            if (e->d_type == DT_DIR) continue;
            if (!isPlace(e->d_name)) continue;
            strncpy(files[nfiles], e->d_name, 63); files[nfiles][63] = 0;
            char path[160]; struct stat st;
            snprintf(path, sizeof path, "%s/%s", DIRS[di], e->d_name);
            fkb[nfiles] = stat(path, &st) == 0 ? (int)(st.st_size / 1024) : 0;
            fdir[nfiles] = di;
            nfiles++;
        }
        closedir(d);
    }
}

static char loadTitle[64];
static void loadProg(const char *step, int pct) { uiLoading(loadTitle, step, pct); subFlush(); }

// ---- XML (.rbxlx / text .rbxl) parsing ------------------------------------
static const char *findIn(const char *p, const char *end, const char *key) {
    const char *r = strstr(p, key);
    return (r && r < end) ? r : NULL;
}
static float tagF(const char *p, const char *end, const char *tag) {
    const char *r = findIn(p, end, tag);
    return r ? (float)atof(r + strlen(tag)) : 0;
}
static const char *valOf(const char *it, const char *pe, const char *key) {
    const char *k = findIn(it, pe, key);
    if (!k) return NULL;
    k = strchr(k, '>');
    return k ? k + 1 : NULL;
}

#define ISCLS(x) (!strncmp(cls, x "\"", sizeof(x)))
static int shapeOfClass(const char *cls, int *seat, int *spawn) {
    *seat = *spawn = 0;
    if (ISCLS("Part") || ISCLS("Platform") || ISCLS("FlagStand") || ISCLS("SkateboardPlatform") ||
        ISCLS("TrussPart") || ISCLS("MeshPart")) return SH_BLOCK;
    if (ISCLS("SpawnLocation")) { *spawn = 1; return SH_BLOCK; }
    if (ISCLS("Seat") || ISCLS("VehicleSeat")) { *seat = 1; return SH_BLOCK; }
    if (ISCLS("WedgePart") || ISCLS("CornerWedgePart")) return SH_WEDGE;
    return -1;
}

static void parseXml(const char *buf) {
    const char *p = buf;
    size_t total = strlen(buf); int iter = 0;
    int stack[64], cont[64], d = 0;
    while (1) {
        const char *it = strstr(p, "<Item class=\"");
        const char *cl = strstr(p, "</Item>");
        if (!it && !cl) break;
        if (cl && (!it || cl < it)) { if (d > 0) d--; p = cl + 7; continue; }
        const char *cls = it + 13;
        const char *pe = strstr(it, "</Properties>");
        if (!pe) break;
        if ((++iter & 31) == 0) {
            char m[40]; snprintf(m, sizeof m, "Building: %d parts %d scripts", nparts, nscripts);
            loadProg(m, 12 + (int)((long long)(p - buf) * 80 / (long long)(total ? total : 1)));
        }
        int idx = -1, seat, spawn;
        int pc = (d > 0 && d - 1 < 64) ? cont[d - 1] : 0, myc = pc;
        if (ISCLS("Model") || ISCLS("Folder")) {
            if (nmodels < 64) {
                Model *mo = &models[nmodels]; strcpy(mo->name, "Model"); mo->parent = pc; mo->alive = 1;
                const char *nm = valOf(it, pe, "name=\"Name\"");
                if (nm) { int i = 0; while (nm[i] && nm[i] != '<' && i < 23) { mo->name[i] = nm[i]; i++; } mo->name[i] = 0; }
                myc = nmodels++;
            }
        } else if (ISCLS("Workspace")) myc = 0;
        int shape = shapeOfClass(cls, &seat, &spawn);
        int par = (d > 0 && d - 1 < 64) ? stack[d - 1] : -1;
        if (shape >= 0 && nparts < MAXP) {
            const char *s = findIn(it, pe, "name=\"size\"");
            if (!s) s = findIn(it, pe, "name=\"Size\"");
            const char *c = findIn(it, pe, "name=\"CFrame\"");
            if (s && c) {
                float sx = tagF(s, pe, "<X>"), sy = tagF(s, pe, "<Y>"), sz = tagF(s, pe, "<Z>");
                float x = tagF(c, pe, "<X>"), y = tagF(c, pe, "<Y>"), z = tagF(c, pe, "<Z>");
                u16 col = RGB15(18, 18, 18);
                const char *k = valOf(it, pe, "name=\"Color3uint8\"");
                if (k) {
                    unsigned long v = strtoul(k, NULL, 10);
                    col = RGB15((v >> 19) & 31, (v >> 11) & 31, (v >> 3) & 31);
                } else {
                    const char *c3 = findIn(it, pe, "<Color3 name=\"Color\"");
                    const char *bc = valOf(it, pe, "name=\"BrickColor\"");
                    if (c3) {
                        col = RGB15((int)(tagF(c3, pe, "<R>") * 31), (int)(tagF(c3, pe, "<G>") * 31), (int)(tagF(c3, pe, "<B>") * 31));
                    } else if (bc) brickColor(atoi(bc), &col);
                }
                int n = addPart(x, y, z, sx, sy, sz, col);
                if (n >= 0) {
                    Part *q = &parts[n];
                    const char *sh = valOf(it, pe, "name=\"shape\"");
                    if (!sh) sh = valOf(it, pe, "name=\"Shape\"");
                    if (shape == SH_BLOCK && sh) { int v = atoi(sh); q->shape = v == 0 ? SH_BALL : v == 2 ? SH_CYL : SH_BLOCK; }
                    else q->shape = shape;
                    // full rotation matrix
                    const char *r00 = findIn(c, pe, "<R00>");
                    if (r00) {
                        static const char *T[9] = {"<R00>", "<R01>", "<R02>", "<R10>", "<R11>", "<R12>", "<R20>", "<R21>", "<R22>"};
                        for (int i = 0; i < 9; i++) q->rot[i] = tagF(c, pe, T[i]);
                    }
                    partFinalize(q);
                    const char *nm = valOf(it, pe, "name=\"Name\"");
                    if (nm) { int i = 0; while (nm[i] && nm[i] != '<' && i < 23) { q->name[i] = nm[i]; i++; } q->name[i] = 0; }
                    const char *cc = valOf(it, pe, "name=\"CanCollide\"");
                    if (cc && !strncmp(cc, "false", 5)) q->solid = 0;
                    const char *tr = valOf(it, pe, "name=\"Transparency\"");
                    if (tr) { q->trans = (float)atof(tr); if (q->trans > 0.95f) q->vis = 0; }
                    const char *ts = valOf(it, pe, "name=\"TopSurface\"");
                    if (!ts) ts = valOf(it, pe, "name=\"topSurface\"");
                    if (ts) q->stud = atoi(ts) == 3;
                    q->seat = seat; q->model = pc;
                    if (spawn) { spawnX = x * S; spawnY = (y + sy * 0.5f + 3) * S; spawnZ = z * S; }
                    idx = n;
                }
            }
        } else if ((ISCLS("Script") || ISCLS("LocalScript")) && nscripts < MAXS) {
            const char *so = findIn(it, pe, "name=\"Source\"");
            const char *cd = so ? strstr(so, "<![CDATA[") : NULL;
            const char *ce = cd ? strstr(cd + 9, "]]>") : NULL;
            if (cd && ce) {
                int len = (int)(ce - (cd + 9));
                if (len > MAXSRC) len = MAXSRC;
                char *s = (char *)malloc(len + 1);
                if (s) { memcpy(s, cd + 9, len); s[len] = 0; scripts[nscripts].src = s; scripts[nscripts].part = par; scripts[nscripts].model = pc; nscripts++; }
            }
        } else if ((ISCLS("Fire") || ISCLS("Smoke") || ISCLS("Sparkles")) && par >= 0 && nemit < MAXFX) {
            emit[nemit].part = par; emit[nemit].kind = ISCLS("Fire") ? 1 : ISCLS("Smoke") ? 2 : 3; nemit++;
        } else if (ISCLS("Lighting")) {
            const char *tod = valOf(it, pe, "name=\"TimeOfDay\"");
            if (tod) setTime((float)atoi(tod));
        }
        if (d < 64) { stack[d] = idx; cont[d] = myc; }
        d++;
        p = pe + 13;
    }
}

static void loadPlaceBuf(char *buf, long rd, long sz) {
    if (sz > MAXREAD) addLog("File big: read first 1.5MB");
    if (!strncmp(buf, "<roblox!", 8)) {
        addLog("Binary .rbxl: not yet,");
        addLog("save as .rbxlx in Studio.");
        defaultWorld();
    } else {
        loadProg("Building the world...", 12);
        parseXml(buf);
        char m[32]; snprintf(m, 32, "%d parts %d scripts", nparts, nscripts); addLog(m);
        if (nparts == 0) { addLog("No parts found"); defaultWorld(); }
    }
    (void)rd;
}
static void loadPlace(const char *name, int di) {
    char path[160];
    snprintf(path, sizeof path, "%s/%s", DIRS[di], name);
    strncpy(placeName, name, 63); placeName[63] = 0;
    freeScripts();
    nparts = 0; nlog = 0; nemit = 0; nmodels = 1;
    spawnX = 0; spawnY = 5 * S; spawnZ = 0;
    setTime(14);
    loadProg("Opening file...", 4);
    FILE *f = fopen(path, "rb");
    if (!f) { addLog("Cannot open file"); defaultWorld(); return; }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    long want = sz > MAXREAD ? MAXREAD : sz;
    char *buf = (char *)malloc(want + 1);
    if (!buf) { fclose(f); addLog("Out of memory"); defaultWorld(); return; }
    long rd = 0;
    while (rd < want) {
        long chunk = want - rd > 65536 ? 65536 : want - rd;
        long n = (long)fread(buf + rd, 1, chunk, f);
        if (n <= 0) break;
        rd += n;
        char m[40]; snprintf(m, sizeof m, "Reading file: %ld / %ld KB", rd / 1024, want / 1024);
        loadProg(m, 4 + (int)(rd * 8 / (want ? want : 1)));
    }
    buf[rd] = 0; fclose(f);
    loadPlaceBuf(buf, rd, sz);
    free(buf);
}

// ------------------------------------------------------- particles/effects ----
static unsigned rngs = 12345;
static float frand(void) { rngs = rngs * 1664525u + 1013904223u; return ((rngs >> 8) & 0xFFFF) / 65535.0f; }
static void spawnP(float x, float y, float z, float vx, float vy, float vz, int life, u16 col, float size) {
    for (int i = 0; i < MAXPT; i++)
        if (pts[i].life <= 0) { pts[i] = (Particle){x, y, z, vx, vy, vz, (short)life, col, size}; return; }
}
static void explode(float x, float y, float z, float r) {
    for (int i = 0; i < 28; i++) {
        float a = frand() * 6.283f, b = (frand() - 0.3f) * 2.0f, s = 0.03f + frand() * 0.06f;
        spawnP(x, y, z, cosf(a) * s * 1.5f, b * s * 2, sinf(a) * s * 1.5f, 26 + (int)(frand() * 14),
               frand() > 0.5f ? RGB15(31, 18 + (int)(frand() * 10), 2) : RGB15(31, 6, 1), 0.07f + frand() * 0.06f);
    }
    float rr = r * S;
    float dx = px - x, dy = (py + 0.6f) - y, dz = pz - z;
    if (dx * dx + dy * dy + dz * dz < rr * rr) { plHealth = 0; needRespawn = 1; }
    for (int i = 0; i < nparts; i++) {
        Part *p = &parts[i];
        if (p->anchored) continue;
        float ex = p->x - x, ey = p->y - y, ez = p->z - z;
        if (ex * ex + ey * ey + ez * ez < rr * rr) { p->asleep = 0; p->vy = 0.2f; }
    }
}
static void updateEffects(void) {
    for (int i = 0; i < nemit; i++) {
        Part *p = &parts[emit[i].part];
        if (p->hx == 0 || fabsf(p->x - px) > 8 || fabsf(p->z - pz) > 8) continue;
        if (frand() > 0.55f) continue;
        float tx = p->x + (frand() - 0.5f) * p->hx, tz = p->z + (frand() - 0.5f) * p->hz, ty = p->y + p->hy;
        switch (emit[i].kind) {
            case 1: spawnP(tx, ty, tz, 0, 0.02f + frand() * 0.02f, 0, 16 + (int)(frand() * 10), frand() > 0.4f ? RGB15(31, 15 + (int)(frand() * 12), 2) : RGB15(31, 28, 6), 0.06f + frand() * 0.04f); break;
            case 2: spawnP(tx, ty, tz, (frand() - 0.5f) * 0.01f, 0.015f, 0, 30, RGB15(14, 14, 14), 0.08f + frand() * 0.05f); break;
            default: spawnP(tx, ty + frand() * 0.4f, tz, (frand() - 0.5f) * 0.02f, 0.01f, (frand() - 0.5f) * 0.02f, 14, frand() > 0.5f ? RGB15(31, 31, 31) : RGB15(31, 31, 8), 0.03f);
        }
    }
    for (int i = 0; i < MAXPT; i++) {
        if (pts[i].life <= 0) continue;
        pts[i].life--; pts[i].x += pts[i].vx; pts[i].y += pts[i].vy; pts[i].z += pts[i].vz;
        pts[i].vy -= 0.0005f;
    }
}

// ------------------------------------------------------------------ Lua ----
static lua_State *L;
static const char PRELUDE[] =
"local cache, sigs, handlers, sched, diedH = {}, {}, {}, {}, {}\n"
"local RunService, wrap, container, part\n"
"local now = 0\n"
"local dummy\n"
"dummy = setmetatable({}, {__index = function() return dummy end, __newindex = function() end, __call = function() return dummy end})\n"
"local function spawn(f, ...)\n"
"  local co = coroutine.create(f)\n"
"  local ok, err = coroutine.resume(co, ...)\n"
"  if not ok then __log(tostring(err)) end\n"
"  return co\n"
"end\n"
"function wait(t)\n"
"  t = tonumber(t) or 0.03\n"
"  local co, ismain = coroutine.running()\n"
"  if ismain then return t end\n"
"  sched[#sched + 1] = {co, now + t}\n"
"  coroutine.yield()\n"
"  return t\n"
"end\n"
"function __tick(dt)\n"
"  now = now + dt\n"
"  for i = #sched, 1, -1 do\n"
"    local s = sched[i]\n"
"    if s and s[2] <= now then\n"
"      table.remove(sched, i)\n"
"      local ok, err = coroutine.resume(s[1], dt)\n"
"      if not ok then __log(tostring(err)) end\n"
"    end\n"
"  end\n"
"  if RunService then\n"
"    RunService.Stepped._tick(dt); RunService.Heartbeat._tick(dt); RunService.RenderStepped._tick(dt)\n"
"  end\n"
"end\n"
"function print(...)\n"
"  local t = {}\n"
"  for i = 1, select(\"#\", ...) do t[i] = tostring((select(i, ...))) end\n"
"  __log(table.concat(t, \" \"))\n"
"end\n"
"warn = print\n"
"spawn_ = spawn\n"
"function delay(t, f, ...) local a = {...}; spawn(function() wait(t); f(table.unpack(a)) end) end\n"
"task = {wait = wait, spawn = function(f, ...) return spawn(f, ...) end, delay = delay}\n"
"_G.spawn = function(f, ...) return spawn(f, ...) end\n"
"function tick() return now end\n"
"function time() return now end\n"
"typeof = type\n"
"os = {time = function() return math.floor(now) end, clock = function() return now end}\n"
"unpack = table.unpack\n"
"function math.clamp(x, a, b) if x < a then return a elseif x > b then return b end return x end\n"
"function math.round(x) return math.floor(x + 0.5) end\n"
"function math.sign(x) if x > 0 then return 1 elseif x < 0 then return -1 end return 0 end\n"
"function table.find(t, v) for i, x in ipairs(t) do if x == v then return i end end end\n"
"Vector3 = {}\n"
"Vector3.__index = function(t, k)\n"
"  if k == \"Magnitude\" then return math.sqrt(t.X * t.X + t.Y * t.Y + t.Z * t.Z) end\n"
"  if k == \"Unit\" then\n"
"    local m = math.sqrt(t.X * t.X + t.Y * t.Y + t.Z * t.Z); if m == 0 then m = 1 end\n"
"    return Vector3.new(t.X / m, t.Y / m, t.Z / m)\n"
"  end\n"
"  return Vector3[k]\n"
"end\n"
"function Vector3.Dot(a, b) return a.X * b.X + a.Y * b.Y + a.Z * b.Z end\n"
"function Vector3.Cross(a, b) return Vector3.new(a.Y * b.Z - a.Z * b.Y, a.Z * b.X - a.X * b.Z, a.X * b.Y - a.Y * b.X) end\n"
"function Vector3.new(x, y, z) return setmetatable({X = x or 0, Y = y or 0, Z = z or 0}, Vector3) end\n"
"Vector3.__add = function(a, b) return Vector3.new(a.X + b.X, a.Y + b.Y, a.Z + b.Z) end\n"
"Vector3.__sub = function(a, b) return Vector3.new(a.X - b.X, a.Y - b.Y, a.Z - b.Z) end\n"
"Vector3.__mul = function(a, b)\n"
"  if type(a) == \"number\" then a, b = b, a end\n"
"  if type(b) == \"number\" then return Vector3.new(a.X * b, a.Y * b, a.Z * b) end\n"
"  return Vector3.new(a.X * b.X, a.Y * b.Y, a.Z * b.Z)\n"
"end\n"
"Vector3.__div = function(a, b) return Vector3.new(a.X / b, a.Y / b, a.Z / b) end\n"
"Vector3.__eq = function(a, b) return a.X == b.X and a.Y == b.Y and a.Z == b.Z end\n"
"Vector3.__tostring = function(v) return v.X .. \", \" .. v.Y .. \", \" .. v.Z end\n"
"Vector3.zero = Vector3.new(0, 0, 0)\n"
"Color3 = {}\n"
"Color3.__index = Color3\n"
"function Color3.new(r, g, b) return setmetatable({R = r or 0, G = g or 0, B = b or 0}, Color3) end\n"
"function Color3.fromRGB(r, g, b) return Color3.new((r or 0) / 255, (g or 0) / 255, (b or 0) / 255) end\n"
"Color3.__tostring = function(c) return c.R .. \", \" .. c.G .. \", \" .. c.B end\n"
"BrickColor = {}\n"
"local BC = {[\"Bright red\"] = {196, 40, 28}, [\"Bright blue\"] = {13, 105, 172}, [\"Bright yellow\"] = {245, 205, 48},\n"
"  [\"Bright green\"] = {75, 151, 75}, [\"White\"] = {242, 243, 243}, [\"Black\"] = {27, 42, 53}, [\"Really red\"] = {255, 0, 0},\n"
"  [\"Really blue\"] = {0, 0, 255}, [\"Lime green\"] = {0, 255, 0}, [\"Hot pink\"] = {255, 102, 204},\n"
"  [\"Bright orange\"] = {218, 133, 65}, [\"Medium stone grey\"] = {163, 162, 165}, [\"Really black\"] = {0, 0, 0},\n"
"  [\"New Yeller\"] = {255, 255, 0}, [\"Cyan\"] = {4, 175, 236}, [\"Royal purple\"] = {98, 37, 209}}\n"
"function BrickColor.new(n)\n"
"  local c = BC[n] or {163, 162, 165}\n"
"  return {Name = n, Color = Color3.fromRGB(c[1], c[2], c[3])}\n"
"end\n"
"CFrame = {}\n"
"function CFrame.new(x, y, z)\n"
"  if type(x) == \"table\" then x, y, z = x.X, x.Y, x.Z end\n"
"  local v = Vector3.new(x, y, z)\n"
"  return {X = v.X, Y = v.Y, Z = v.Z, Position = v}\n"
"end\n"
"local function sig(i, name)\n"
"  sigs[name] = sigs[name] or {}\n"
"  handlers[name] = handlers[name] or {}\n"
"  local sg = sigs[name][i]\n"
"  if sg then return sg end\n"
"  sg = {}\n"
"  handlers[name][i] = {}\n"
"  sg.Connect = function(self, fn)\n"
"    local list = handlers[name][i]\n"
"    table.insert(list, fn)\n"
"    __listen(i)\n"
"    return {Disconnect = function() for k, f in ipairs(list) do if f == fn then table.remove(list, k) break end end end}\n"
"  end\n"
"  sg.connect = sg.Connect\n"
"  sg.Wait = function() wait(0.1) end\n"
"  sigs[name][i] = sg\n"
"  return sg\n"
"end\n"
"local function fire(name, i)\n"
"  local hs = handlers[name] and handlers[name][i]\n"
"  if hs then for _, fn in ipairs(hs) do spawn(fn, __root) end end\n"
"end\n"
"function __fire(i) fire(\"Touched\", i) end\n"
"function __leave(i) fire(\"TouchEnded\", i) end\n"
"local VEC = {Position = true, Size = true}\n"
"local METH = {\n"
"  Destroy = function(self) __set(self.__i, \"Destroy\") end,\n"
"  Clone = function(self) local j = __clone(self.__i); if j then return part(j) end end,\n"
"  IsA = function(self, c) return c == \"BasePart\" or c == \"Part\" or c == \"Instance\" end,\n"
"  FindFirstChild = function() return nil end,\n"
"  GetChildren = function() return {} end,\n"
"}\n"
"local PartMT = {}\n"
"function PartMT.__index(t, k)\n"
"  local i = rawget(t, \"__i\")\n"
"  if k == \"Touched\" or k == \"TouchEnded\" then return sig(i, k) end\n"
"  if k == \"Parent\" then return container(__pparent(i)) end\n"
"  if k == \"ClassName\" then return \"Part\" end\n"
"  if METH[k] then return METH[k] end\n"
"  if VEC[k] then return Vector3.new(__get(i, k)) end\n"
"  if k == \"Color\" then return Color3.new(__get(i, \"Color\")) end\n"
"  if k == \"CFrame\" then return CFrame.new(__get(i, \"Position\")) end\n"
"  return __get(i, k)\n"
"end\n"
"function PartMT.__newindex(t, k, v)\n"
"  local i = rawget(t, \"__i\")\n"
"  if VEC[k] then __set(i, k, v.X, v.Y, v.Z)\n"
"  elseif k == \"CFrame\" then __set(i, \"Position\", v.X, v.Y, v.Z)\n"
"  elseif k == \"Color\" then __set(i, k, v.R, v.G, v.B)\n"
"  elseif k == \"BrickColor\" then __set(i, \"Color\", v.Color.R, v.Color.G, v.Color.B)\n"
"  elseif k == \"Parent\" then\n"
"    local m = 0\n"
"    if type(v) == \"table\" and rawget(v, \"__m\") then m = rawget(v, \"__m\") end\n"
"    __psetparent(i, m)\n"
"  else __set(i, k, v) end\n"
"end\n"
"function part(i)\n"
"  local p = cache[i]\n"
"  if not p then p = setmetatable({__i = i}, PartMT); cache[i] = p end\n"
"  return p\n"
"end\n"
"workspace = setmetatable({Name = \"Workspace\", ClassName = \"Workspace\"}, {__index = function(t, k)\n"
"  if k == \"FindFirstChild\" or k == \"WaitForChild\" then\n"
"    return function(self, n)\n"
"      local kind, i = __child(0, n)\n"
"      if kind then return wrap(kind, i) end\n"
"      local j = __find(n); if j then return part(j) end\n"
"    end\n"
"  end\n"
"  if k == \"GetChildren\" then\n"
"    return function() local r, l = {}, __children(0); for x = 1, #l, 2 do r[#r + 1] = wrap(l[x], l[x + 1]) end; return r end\n"
"  end\n"
"  if k == \"IsA\" then return function(self, c) return c == \"Workspace\" or c == \"Instance\" end end\n"
"  local kind, i = __child(0, k)\n"
"  if kind then return wrap(kind, i) end\n"
"  local j = __find(k); if j then return part(j) end\n"
"end})\n"
"function wrap(kind, idx) if kind == 1 then return part(idx) elseif kind == 2 then return container(idx) end end\n"
"local ccache = {}\n"
"local METHM = {\n"
"  FindFirstChild = function(self, n) local kind, i = __child(rawget(self, \"__m\"), n); if kind then return wrap(kind, i) end end,\n"
"  GetChildren = function(self) local r, l = {}, __children(rawget(self, \"__m\")); for x = 1, #l, 2 do r[#r + 1] = wrap(l[x], l[x + 1]) end; return r end,\n"
"  MoveTo = function(self, v)\n"
"    local m = rawget(self, \"__m\"); local cx, cy, cz = __mcenter(m)\n"
"    __mmove(m, v.X - cx, v.Y - cy, v.Z - cz)\n"
"  end,\n"
"  Destroy = function(self) __mdestroy(rawget(self, \"__m\")) end,\n"
"  IsA = function(self, c) return c == \"Model\" or c == \"Folder\" or c == \"Instance\" end,\n"
"}\n"
"local ContMT = {}\n"
"function ContMT.__index(t, k)\n"
"  local mi = rawget(t, \"__m\")\n"
"  if k == \"Name\" then return __mname(mi) end\n"
"  if k == \"Parent\" then return container(__mparent(mi)) end\n"
"  if k == \"ClassName\" then return \"Model\" end\n"
"  if METHM[k] then return METHM[k] end\n"
"  local kids = rawget(t, \"__kids\"); if kids and kids[k] then return kids[k] end\n"
"  local kind, i = __child(mi, k); if kind then return wrap(kind, i) end\n"
"end\n"
"local playerRef\n"
"function ContMT.__newindex(t, k, v)\n"
"  local mi = rawget(t, \"__m\")\n"
"  if k == \"Name\" then __msetname(mi, tostring(v))\n"
"  elseif k == \"Parent\" then\n"
"    local m = 0\n"
"    if type(v) == \"table\" and rawget(v, \"__m\") then m = rawget(v, \"__m\") end\n"
"    __msetparent(mi, m)\n"
"    if v == playerRef then playerRef[__mname(mi)] = t end\n"
"  end\n"
"end\n"
"function container(mi)\n"
"  if mi == 0 then return workspace end\n"
"  local c = ccache[mi]\n"
"  if not c then c = setmetatable({__m = mi}, ContMT); ccache[mi] = c end\n"
"  return c\n"
"end\n"
"local hum = setmetatable({Name = \"Humanoid\", ClassName = \"Humanoid\", Died = {\n"
"  Connect = function(self, fn) diedH[#diedH + 1] = fn; return {Disconnect = function() end} end}}, {\n"
"  __index = function(t, k) return __getp(k) end,\n"
"  __newindex = function(t, k, v) __setp(k, v) end})\n"
"rawset(hum, \"TakeDamage\", function(self, n) __setp(\"Health\", __getp(\"Health\") - (n or 0)) end)\n"
"local char = {Name = \"Character\", Humanoid = hum, Parent = workspace, ClassName = \"Model\"}\n"
"for _, nm in ipairs({\"Head\", \"Torso\", \"Left Arm\", \"Right Arm\", \"Left Leg\", \"Right Leg\"}) do\n"
"  char[nm] = setmetatable({Name = nm, ClassName = \"Part\", Parent = char}, {\n"
"    __index = function(t, k) if k == \"Color\" then return Color3.new(__getcol(nm)) end end,\n"
"    __newindex = function(t, k, v)\n"
"      if k == \"Color\" then __setcol(nm, v.R, v.G, v.B)\n"
"      elseif k == \"BrickColor\" then __setcol(nm, v.Color.R, v.Color.G, v.Color.B) end\n"
"    end})\n"
"end\n"
"local root = setmetatable({Name = \"HumanoidRootPart\", ClassName = \"Part\"}, {\n"
"  __index = function(t, k)\n"
"    if k == \"Position\" then return Vector3.new(__getp(\"Position\")) end\n"
"    if k == \"Parent\" then return char end\n"
"  end,\n"
"  __newindex = function(t, k, v) if k == \"Position\" then __setp(\"Position\", v.X, v.Y, v.Z) end end})\n"
"char.HumanoidRootPart = root\n"
"__root = root\n"
"char.FindFirstChild = function(self, n) return rawget(self, n) end\n"
"char.FindFirstChildOfClass = function(self, c) if c == \"Humanoid\" then return hum end end\n"
"function __died() for _, f in ipairs(diedH) do spawn(f) end end\n"
"local function newSignal()\n"
"  local hs = {}\n"
"  return {Connect = function(self, fn) hs[#hs + 1] = fn; return {Disconnect = function() end} end,\n"
"          _fire = function(...) for _, f in ipairs(hs) do spawn(f, ...) end end}\n"
"end\n"
"local player = {Name = \"Player\", UserId = 1, Character = char}\n"
"playerRef = player\n"
"player.CharacterAdded = newSignal()\n"
"local Players = {LocalPlayer = player, GetPlayerFromCharacter = function() return player end,\n"
"  GetPlayers = function() return {player} end, PlayerAdded = newSignal(), PlayerRemoving = newSignal()}\n"
"local Lighting = setmetatable({}, {__newindex = function(t, k, v)\n"
"  if k == \"TimeOfDay\" then __time(tonumber(string.match(tostring(v), \"^(%d+)\")) or 14) end\n"
"  rawset(t, k, v)\n"
"end})\n"
"local function newTick()\n"
"  local hs = {}\n"
"  return {Connect = function(self, fn)\n"
"    hs[#hs + 1] = fn\n"
"    return {Disconnect = function() for k, f in ipairs(hs) do if f == fn then table.remove(hs, k) break end end end}\n"
"  end,\n"
"  _tick = function(dt) for k = #hs, 1, -1 do local ok, err = pcall(hs[k], dt); if not ok then __log(tostring(err)); table.remove(hs, k) end end end}\n"
"end\n"
"RunService = {Heartbeat = newTick(), Stepped = newTick(), RenderStepped = newTick()}\n"
"local Debris = {AddItem = function(self, o, t)\n"
"  delay(t or 10, function() if o and o.Destroy then o:Destroy() end end)\n"
"end}\n"
"game = setmetatable({Workspace = workspace, Players = Players, Lighting = Lighting, Debris = Debris, RunService = RunService,\n"
"  GetService = function(self, n)\n"
"    if n == \"Workspace\" then return workspace elseif n == \"Players\" then return Players\n"
"    elseif n == \"Lighting\" then return Lighting elseif n == \"Debris\" then return Debris\n"
"    elseif n == \"RunService\" then return RunService end\n"
"    return dummy\n"
"  end}, {__index = function() return dummy end})\n"
"local VALUES = {IntValue = 0, NumberValue = 0, StringValue = \"\", BoolValue = false, ObjectValue = false}\n"
"local nslot = 0\n"
"local function valueObj(cn)\n"
"  local st = {ClassName = cn, Name = cn, Value = VALUES[cn], Destroy = function() end}\n"
"  local function push()\n"
"    if st.__slot then __score(st.__slot, tostring(st.Name), tostring(st.Value)) end\n"
"  end\n"
"  return setmetatable({}, {\n"
"    __index = function(t, k) return st[k] end,\n"
"    __newindex = function(t, k, v)\n"
"      st[k] = v\n"
"      if k == \"Parent\" and type(v) == \"table\" then\n"
"        if rawget(v, \"__m\") then\n"
"          local kids = rawget(v, \"__kids\")\n"
"          if not kids then kids = {}; rawset(v, \"__kids\", kids) end\n"
"          kids[st.Name] = t\n"
"        else rawset(v, st.Name, t) end\n"
"        if v.Name == \"leaderstats\" and not st.__slot and nslot < 4 then st.__slot = nslot; nslot = nslot + 1 end\n"
"        push()\n"
"      elseif k == \"Value\" or k == \"Name\" then push() end\n"
"    end})\n"
"end\n"
"local FX = {Fire = 1, Smoke = 2, Sparkles = 3}\n"
"local function effect(cn)\n"
"  local o = {ClassName = cn, Name = cn}\n"
"  o.Destroy = function(self) if cn == \"Message\" or cn == \"Hint\" then __msg(\"\", 0) end end\n"
"  return setmetatable(o, {__newindex = function(t, k, v)\n"
"    rawset(t, k, v)\n"
"    if k == \"Parent\" and v ~= nil then\n"
"      if FX[cn] then\n"
"        if type(v) == \"table\" and rawget(v, \"__i\") then __fx(v.__i, FX[cn]) end\n"
"      elseif cn == \"Explosion\" then\n"
"        local p = rawget(t, \"Position\") or Vector3.new(0, 0, 0)\n"
"        __explode(p.X, p.Y, p.Z, rawget(t, \"BlastRadius\") or 4)\n"
"      elseif cn == \"Message\" or cn == \"Hint\" then\n"
"        __msg(tostring(rawget(t, \"Text\") or \"\"), cn == \"Hint\" and 2 or 1)\n"
"      end\n"
"    elseif k == \"Text\" and (cn == \"Message\" or cn == \"Hint\") and rawget(t, \"Parent\") then\n"
"      __msg(tostring(v), cn == \"Hint\" and 2 or 1)\n"
"    end\n"
"  end})\n"
"end\n"
"Instance = {new = function(cn, parent)\n"
"  local o\n"
"  if cn == \"Part\" or cn == \"SpawnLocation\" or cn == \"Seat\" or cn == \"WedgePart\" then\n"
"    local i = __new(cn == \"WedgePart\" and 3 or 0)\n"
"    if i then o = part(i) end\n"
"  elseif FX[cn] or cn == \"Explosion\" or cn == \"Message\" or cn == \"Hint\" then\n"
"    o = effect(cn)\n"
"  elseif VALUES[cn] ~= nil then\n"
"    o = valueObj(cn)\n"
"  elseif cn == \"Model\" or cn == \"Folder\" then\n"
"    local mi = __newmodel(); if mi then o = container(mi) end\n"
"  end\n"
"  if not o then return dummy end\n"
"  if parent then o.Parent = parent end\n"
"  return o\n"
"end}\n"
"function __start()\n"
"  Players.PlayerAdded._fire(player)\n"
"  player.CharacterAdded._fire(char)\n"
"end\n"
"function __respawned() player.CharacterAdded._fire(char) end\n"
"function __run(src, pi, mi)\n"
"  local env = setmetatable({script = {Name = \"Script\", Parent = pi and part(pi) or container(mi or 0)}}, {__index = _G})\n"
"  local f, err = load(src, \"=script\", \"t\", env)\n"
"  if not f then __log(tostring(err)); return end\n"
"  spawn(f)\n"
"end\n"
;

static int pidx(lua_State *l, int n) {
    int i = (int)luaL_checkinteger(l, n) - 1;
    if (i < 0 || i >= nparts) luaL_error(l, "bad part");
    return i;
}
static int l_log(lua_State *l) { addLogWrap(luaL_checkstring(l, 1)); return 0; }
static int l_count(lua_State *l) { lua_pushinteger(l, nparts); return 1; }
static int l_find(lua_State *l) {
    const char *n = luaL_checkstring(l, 1);
    for (int i = 0; i < nparts; i++)
        if (parts[i].hx > 0 && !strcmp(parts[i].name, n)) { lua_pushinteger(l, i + 1); return 1; }
    lua_pushnil(l); return 1;
}
static int l_get(lua_State *l) {
    Part *p = &parts[pidx(l, 1)];
    const char *k = luaL_checkstring(l, 2);
    if (!strcmp(k, "Position")) { lua_pushnumber(l, p->x / S); lua_pushnumber(l, p->y / S); lua_pushnumber(l, p->z / S); return 3; }
    if (!strcmp(k, "Size")) { lua_pushnumber(l, p->lhx * 2 / S); lua_pushnumber(l, p->lhy * 2 / S); lua_pushnumber(l, p->lhz * 2 / S); return 3; }
    if (!strcmp(k, "Color")) {
        lua_pushnumber(l, (p->col & 31) / 31.0f); lua_pushnumber(l, ((p->col >> 5) & 31) / 31.0f);
        lua_pushnumber(l, ((p->col >> 10) & 31) / 31.0f); return 3;
    }
    if (!strcmp(k, "Name")) { lua_pushstring(l, p->name); return 1; }
    if (!strcmp(k, "Transparency")) { lua_pushnumber(l, p->trans); return 1; }
    if (!strcmp(k, "CanCollide")) { lua_pushboolean(l, p->solid); return 1; }
    if (!strcmp(k, "Anchored")) { lua_pushboolean(l, p->anchored); return 1; }
    lua_pushnil(l); return 1;
}
static int c5(float v) { int i = (int)(v * 31.0f + 0.5f); return i < 0 ? 0 : (i > 31 ? 31 : i); }
static int l_set(lua_State *l) {
    Part *p = &parts[pidx(l, 1)];
    const char *k = luaL_checkstring(l, 2);
    if (!strcmp(k, "Position")) { p->x = luaL_checknumber(l, 3) * S; p->y = luaL_checknumber(l, 4) * S; p->z = luaL_checknumber(l, 5) * S; p->asleep = 0; p->vy = 0; }
    else if (!strcmp(k, "Size")) { p->lhx = luaL_checknumber(l, 3) * S * 0.5f; p->lhy = luaL_checknumber(l, 4) * S * 0.5f; p->lhz = luaL_checknumber(l, 5) * S * 0.5f; partFinalize(p); p->asleep = 0; }
    else if (!strcmp(k, "Color")) p->col = RGB15(c5(luaL_checknumber(l, 3)), c5(luaL_checknumber(l, 4)), c5(luaL_checknumber(l, 5)));
    else if (!strcmp(k, "Transparency")) { p->trans = luaL_checknumber(l, 3); p->vis = p->trans < 0.95f; }
    else if (!strcmp(k, "CanCollide")) p->solid = lua_toboolean(l, 3);
    else if (!strcmp(k, "Anchored")) { p->anchored = lua_toboolean(l, 3); p->asleep = 0; p->vy = 0; }
    else if (!strcmp(k, "Name")) { strncpy(p->name, luaL_checkstring(l, 3), 23); p->name[23] = 0; }
    else if (!strcmp(k, "Destroy")) { p->hx = p->hy = p->hz = p->lhx = p->lhy = p->lhz = 0; p->solid = p->vis = p->listen = 0; p->anchored = 1; }
    return 0;
}
static int l_listen(lua_State *l) { parts[pidx(l, 1)].listen = 1; return 0; }
static int l_new(lua_State *l) {
    int n = addPart(0, 12, 0, 4, 1, 2, RGB15(18, 18, 18));
    if (n < 0) { lua_pushnil(l); return 1; }
    parts[n].anchored = 0;
    if ((int)luaL_optinteger(l, 1, 0) == 3) { parts[n].shape = SH_WEDGE; partFinalize(&parts[n]); }
    lua_pushinteger(l, n + 1);
    return 1;
}
static int l_fx(lua_State *l) {
    int i = pidx(l, 1);
    if (nemit < MAXFX) { emit[nemit].part = i; emit[nemit].kind = (int)luaL_checkinteger(l, 2); nemit++; }
    return 0;
}
static int l_explode(lua_State *l) {
    explode((float)luaL_checknumber(l, 1) * S, (float)luaL_checknumber(l, 2) * S, (float)luaL_checknumber(l, 3) * S, (float)luaL_checknumber(l, 4));
    return 0;
}
static int l_msg(lua_State *l) {
    const char *t = luaL_checkstring(l, 1);
    msgKind = (int)luaL_checkinteger(l, 2);
    strncpy(msgText, t, 79); msgText[79] = 0;
    msgTimer = (msgKind && msgText[0]) ? 360 : 0;
    return 0;
}
static int l_time(lua_State *l) { setTime((float)luaL_checknumber(l, 1)); return 0; }
static int l_child(lua_State *l) {
    int mi = (int)luaL_checkinteger(l, 1); const char *n = luaL_checkstring(l, 2);
    for (int i = 0; i < nparts; i++)
        if (parts[i].model == mi && parts[i].hx > 0 && !strcmp(parts[i].name, n)) { lua_pushinteger(l, 1); lua_pushinteger(l, i + 1); return 2; }
    for (int m = 1; m < nmodels; m++)
        if (models[m].alive && models[m].parent == mi && !strcmp(models[m].name, n)) { lua_pushinteger(l, 2); lua_pushinteger(l, m); return 2; }
    lua_pushnil(l); return 1;
}
static int l_children(lua_State *l) {
    int mi = (int)luaL_checkinteger(l, 1), k = 1;
    lua_newtable(l);
    for (int i = 0; i < nparts; i++)
        if (parts[i].model == mi && parts[i].hx > 0) { lua_pushinteger(l, 1); lua_rawseti(l, -2, k++); lua_pushinteger(l, i + 1); lua_rawseti(l, -2, k++); }
    for (int m = 1; m < nmodels; m++)
        if (models[m].alive && models[m].parent == mi) { lua_pushinteger(l, 2); lua_rawseti(l, -2, k++); lua_pushinteger(l, m); lua_rawseti(l, -2, k++); }
    return 1;
}
static int midx(lua_State *l, int n) { int m = (int)luaL_checkinteger(l, n); if (m < 0 || m >= nmodels) luaL_error(l, "bad model"); return m; }
static int l_mname(lua_State *l) { int m = midx(l, 1); lua_pushstring(l, m == 0 ? "Workspace" : models[m].name); return 1; }
static int l_mparent(lua_State *l) { int m = midx(l, 1); lua_pushinteger(l, m == 0 ? 0 : models[m].parent); return 1; }
static int l_msetname(lua_State *l) { int m = midx(l, 1); if (m > 0) { strncpy(models[m].name, luaL_checkstring(l, 2), 23); models[m].name[23] = 0; } return 0; }
static int l_msetparent(lua_State *l) { int m = midx(l, 1); if (m > 0) models[m].parent = (int)luaL_checkinteger(l, 2); return 0; }
static int l_newmodel(lua_State *l) {
    if (nmodels >= 64) { lua_pushnil(l); return 1; }
    strcpy(models[nmodels].name, "Model"); models[nmodels].parent = 0; models[nmodels].alive = 1;
    lua_pushinteger(l, nmodels++); return 1;
}
static int l_pparent(lua_State *l) { lua_pushinteger(l, parts[pidx(l, 1)].model); return 1; }
static int l_psetparent(lua_State *l) { parts[pidx(l, 1)].model = (u8)luaL_checkinteger(l, 2); return 0; }
static int l_mmove(lua_State *l) {
    int m = midx(l, 1); float dx = luaL_checknumber(l, 2) * S, dy = luaL_checknumber(l, 3) * S, dz = luaL_checknumber(l, 4) * S;
    for (int i = 0; i < nparts; i++) if (parts[i].hx > 0 && inModel(parts[i].model, m)) { parts[i].x += dx; parts[i].y += dy; parts[i].z += dz; parts[i].asleep = 0; }
    return 0;
}
static int l_mcenter(lua_State *l) {
    int m = midx(l, 1), n = 0; float x = 0, y = 0, z = 0;
    for (int i = 0; i < nparts; i++) if (parts[i].hx > 0 && inModel(parts[i].model, m)) { x += parts[i].x; y += parts[i].y; z += parts[i].z; n++; }
    if (!n) n = 1;
    lua_pushnumber(l, x / n / S); lua_pushnumber(l, y / n / S); lua_pushnumber(l, z / n / S); return 3;
}
static int l_mdestroy(lua_State *l) {
    int m = midx(l, 1);
    if (m == 0) return 0;
    models[m].alive = 0;
    for (int i = 0; i < nparts; i++) if (inModel(parts[i].model, m)) { Part *p = &parts[i]; p->hx = p->hy = p->hz = p->lhx = p->lhy = p->lhz = 0; p->solid = p->vis = p->listen = 0; p->anchored = 1; }
    return 0;
}
static int l_clone(lua_State *l) {
    int i = pidx(l, 1);
    if (nparts >= MAXP) { lua_pushnil(l); return 1; }
    parts[nparts] = parts[i]; parts[nparts].listen = 0; parts[nparts].touching = 0; parts[nparts].asleep = 0;
    lua_pushinteger(l, ++nparts); return 1;
}
static int limbIdx(const char *n) {
    static const char *N[6] = {"Head", "Torso", "Left Arm", "Right Arm", "Left Leg", "Right Leg"};
    for (int i = 0; i < 6; i++) if (!strcmp(N[i], n)) return i;
    return -1;
}
static int l_setcol(lua_State *l) {
    int i = limbIdx(luaL_checkstring(l, 1));
    if (i >= 0) limbCol[i] = RGB15(c5(luaL_checknumber(l, 2)), c5(luaL_checknumber(l, 3)), c5(luaL_checknumber(l, 4)));
    return 0;
}
static int l_getcol(lua_State *l) {
    int i = limbIdx(luaL_checkstring(l, 1)); u16 c = i >= 0 ? limbCol[i] : 0;
    lua_pushnumber(l, (c & 31) / 31.0f); lua_pushnumber(l, ((c >> 5) & 31) / 31.0f); lua_pushnumber(l, ((c >> 10) & 31) / 31.0f); return 3;
}
static int l_score(lua_State *l) {
    int k = (int)luaL_checkinteger(l, 1);
    if (k < 0 || k > 3) return 0;
    strncpy(stats[k].name, luaL_checkstring(l, 2), 15); stats[k].name[15] = 0;
    strncpy(stats[k].val, luaL_checkstring(l, 3), 11); stats[k].val[11] = 0;
    if (k + 1 > nstats) nstats = k + 1;
    return 0;
}
static int l_getp(lua_State *l) {
    const char *k = luaL_checkstring(l, 1);
    if (!strcmp(k, "Position")) { lua_pushnumber(l, px / S); lua_pushnumber(l, py / S); lua_pushnumber(l, pz / S); return 3; }
    if (!strcmp(k, "Health")) { lua_pushnumber(l, plHealth); return 1; }
    if (!strcmp(k, "MaxHealth")) { lua_pushnumber(l, 100); return 1; }
    if (!strcmp(k, "WalkSpeed")) { lua_pushnumber(l, plWalk); return 1; }
    if (!strcmp(k, "JumpPower")) { lua_pushnumber(l, plJump); return 1; }
    if (!strcmp(k, "Sit")) { lua_pushboolean(l, sitting != 0); return 1; }
    lua_pushnil(l); return 1;
}
static int l_setp(lua_State *l) {
    const char *k = luaL_checkstring(l, 1);
    if (!strcmp(k, "Position")) { px = luaL_checknumber(l, 2) * S; py = luaL_checknumber(l, 3) * S; pz = luaL_checknumber(l, 4) * S; vy = 0; sitting = 0; }
    else if (!strcmp(k, "Health")) { plHealth = luaL_checknumber(l, 2); if (plHealth <= 0) needRespawn = 1; }
    else if (!strcmp(k, "WalkSpeed")) plWalk = luaL_checknumber(l, 2);
    else if (!strcmp(k, "JumpPower")) plJump = luaL_checknumber(l, 2);
    else if (!strcmp(k, "Jump")) { if (lua_toboolean(l, 2)) jumpReq = 1; }
    return 0;
}

static void luaStop(void) { if (L) { lua_close(L); L = NULL; } }
static void luaErr(void) { addLogWrap(lua_tostring(L, -1)); lua_pop(L, 1); }
static void luaStart(void) {
    luaStop();
    if (nscripts == 0) return;
    L = luaL_newstate();
    if (!L) { addLog("Lua: out of memory"); return; }
    luaL_requiref(L, "_G", luaopen_base, 1); lua_pop(L, 1);
    luaL_requiref(L, "table", luaopen_table, 1); lua_pop(L, 1);
    luaL_requiref(L, "string", luaopen_string, 1); lua_pop(L, 1);
    luaL_requiref(L, "math", luaopen_math, 1); lua_pop(L, 1);
    luaL_requiref(L, "coroutine", luaopen_coroutine, 1); lua_pop(L, 1);
    lua_register(L, "__log", l_log);     lua_register(L, "__count", l_count);
    lua_register(L, "__find", l_find);   lua_register(L, "__get", l_get);
    lua_register(L, "__set", l_set);     lua_register(L, "__listen", l_listen);
    lua_register(L, "__new", l_new);     lua_register(L, "__getp", l_getp);
    lua_register(L, "__setp", l_setp);   lua_register(L, "__fx", l_fx);
    lua_register(L, "__explode", l_explode); lua_register(L, "__msg", l_msg);
    lua_register(L, "__time", l_time);
    lua_register(L, "__child", l_child);       lua_register(L, "__children", l_children);
    lua_register(L, "__mname", l_mname);       lua_register(L, "__mparent", l_mparent);
    lua_register(L, "__msetname", l_msetname); lua_register(L, "__msetparent", l_msetparent);
    lua_register(L, "__newmodel", l_newmodel); lua_register(L, "__pparent", l_pparent);
    lua_register(L, "__psetparent", l_psetparent); lua_register(L, "__mmove", l_mmove);
    lua_register(L, "__mcenter", l_mcenter);   lua_register(L, "__mdestroy", l_mdestroy);
    lua_register(L, "__clone", l_clone);       lua_register(L, "__setcol", l_setcol);
    lua_register(L, "__getcol", l_getcol);     lua_register(L, "__score", l_score);
    if (luaL_dostring(L, PRELUDE)) { luaErr(); luaStop(); return; }
    for (int i = 0; i < nscripts; i++) {
        lua_getglobal(L, "__run");
        lua_pushstring(L, scripts[i].src);
        if (scripts[i].part >= 0) lua_pushinteger(L, scripts[i].part + 1); else lua_pushnil(L);
        lua_pushinteger(L, scripts[i].model);
        if (lua_pcall(L, 3, 0, 0)) luaErr();
    }
    lua_getglobal(L, "__start");
    if (lua_pcall(L, 0, 0, 0)) luaErr();
}
static void luaTick(void) {
    if (!L) return;
    lua_getglobal(L, "__tick"); lua_pushnumber(L, 1.0f / 60.0f);
    if (lua_pcall(L, 1, 0, 0)) luaErr();
}
static void luaFire(const char *fn, int arg) {
    if (!L) return;
    lua_getglobal(L, fn);
    int n = 0;
    if (arg > 0) { lua_pushinteger(L, arg); n = 1; }
    if (lua_pcall(L, n, 0, 0)) luaErr();
}

// ------------------------------------------------------------- 3D drawing ----
static u16 shade(u16 c, int f) {
    f = (f * ambient) >> 4;
    int r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    return RGB15((r * f) >> 4, (g * f) >> 4, (b * f) >> 4);
}
#define V(x, y, z, u, v) do { glTexCoord2f((u) * 0.0625f, (v) * 0.0625f); glVertex3f(x, y, z); } while (0)

// mask bits: 1 top, 2 +z, 4 -z, 8 +x, 16 -x.  ou>=0 -> stud texture coords on top
static void boxM(float x0, float y0, float z0, float x1, float y1, float z1, u16 c, int mask, float ou, float ov) {
    glBegin(GL_QUADS);
    if (mask & 1) {
        glColor(shade(c, 16));
        if (ou >= 0) {
            float u1 = ou + (x1 - x0) * 64, v1 = ov + (z1 - z0) * 64;
            V(x0, y1, z0, ou, ov); V(x0, y1, z1, ou, v1); V(x1, y1, z1, u1, v1); V(x1, y1, z0, u1, ov);
        } else { V(x0, y1, z0, 2, 2); V(x0, y1, z1, 2, 2); V(x1, y1, z1, 2, 2); V(x1, y1, z0, 2, 2); }
    }
    if (mask & 2)  { glColor(shade(c, 13)); V(x0, y0, z1, 2, 2); V(x1, y0, z1, 2, 2); V(x1, y1, z1, 2, 2); V(x0, y1, z1, 2, 2); }
    if (mask & 4)  { glColor(shade(c, 10)); V(x0, y0, z0, 2, 2); V(x0, y1, z0, 2, 2); V(x1, y1, z0, 2, 2); V(x1, y0, z0, 2, 2); }
    if (mask & 8)  { glColor(shade(c, 11)); V(x1, y0, z0, 2, 2); V(x1, y1, z0, 2, 2); V(x1, y1, z1, 2, 2); V(x1, y0, z1, 2, 2); }
    if (mask & 16) { glColor(shade(c, 8));  V(x0, y0, z0, 2, 2); V(x0, y0, z1, 2, 2); V(x0, y1, z1, 2, 2); V(x0, y1, z0, 2, 2); }
    if (mask & 32) { glColor(shade(c, 6));  V(x0, y0, z0, 2, 2); V(x1, y0, z0, 2, 2); V(x1, y0, z1, 2, 2); V(x0, y0, z1, 2, 2); }
    glEnd();
}
static void box(float x0, float y0, float z0, float x1, float y1, float z1, u16 c) { boxM(x0, y0, z0, x1, y1, z1, c, 63, -1, 0); }

static float sg[9], cg[9], latY[5], latR[5];
static void initTables(void) {
    for (int i = 0; i < 9; i++) { sg[i] = sinf(i * 0.7853982f); cg[i] = cosf(i * 0.7853982f); }
    for (int k = 0; k < 5; k++) { float a = -1.5707963f + k * 0.7853982f; latY[k] = sinf(a); latR[k] = cosf(a); if (k == 0 || k == 4) latR[k] = 0; }
}
static int lightF(float nx, float ny, float nz) {
    int f = (int)(11 + 5 * ny + 1.5f * nx + 0.5f * nz);
    return f < 6 ? 6 : (f > 16 ? 16 : f);
}
static void ballM(float ex, float ey, float ez, u16 c) {
    glBegin(GL_TRIANGLES);
    for (int s = 0; s < 8; s++) {
        float nx = (cg[s] + cg[s + 1]) * 0.35f, nz = (sg[s] + sg[s + 1]) * 0.35f;
        glColor(shade(c, lightF(nx, -0.6f, nz)));
        V(0, -ey, 0, 2, 2); V(cg[s] * latR[1] * ex, latY[1] * ey, sg[s] * latR[1] * ez, 2, 2); V(cg[s + 1] * latR[1] * ex, latY[1] * ey, sg[s + 1] * latR[1] * ez, 2, 2);
        glColor(shade(c, lightF(nx, 0.6f, nz)));
        V(0, ey, 0, 2, 2); V(cg[s + 1] * latR[3] * ex, latY[3] * ey, sg[s + 1] * latR[3] * ez, 2, 2); V(cg[s] * latR[3] * ex, latY[3] * ey, sg[s] * latR[3] * ez, 2, 2);
    }
    glEnd();
    glBegin(GL_QUADS);
    for (int b = 1; b <= 2; b++)
        for (int s = 0; s < 8; s++) {
            float nx = (cg[s] + cg[s + 1]) * 0.5f, nz = (sg[s] + sg[s + 1]) * 0.5f, ny = (latY[b] + latY[b + 1]) * 0.5f;
            glColor(shade(c, lightF(nx, ny, nz)));
            V(cg[s] * latR[b] * ex, latY[b] * ey, sg[s] * latR[b] * ez, 2, 2);
            V(cg[s + 1] * latR[b] * ex, latY[b] * ey, sg[s + 1] * latR[b] * ez, 2, 2);
            V(cg[s + 1] * latR[b + 1] * ex, latY[b + 1] * ey, sg[s + 1] * latR[b + 1] * ez, 2, 2);
            V(cg[s] * latR[b + 1] * ex, latY[b + 1] * ey, sg[s] * latR[b + 1] * ez, 2, 2);
        }
    glEnd();
}
static void cylM(float ex, float ey, float ez, u16 c) {
    glBegin(GL_QUADS);
    for (int s = 0; s < 8; s++) {
        float nx = (cg[s] + cg[s + 1]) * 0.5f, nz = (sg[s] + sg[s + 1]) * 0.5f;
        glColor(shade(c, lightF(nx, 0, nz)));
        V(cg[s] * ex, -ey, sg[s] * ez, 2, 2); V(cg[s + 1] * ex, -ey, sg[s + 1] * ez, 2, 2);
        V(cg[s + 1] * ex, ey, sg[s + 1] * ez, 2, 2); V(cg[s] * ex, ey, sg[s] * ez, 2, 2);
    }
    glEnd();
    glBegin(GL_TRIANGLES);
    glColor(shade(c, 16));
    for (int s = 0; s < 8; s++) { V(0, ey, 0, 2, 2); V(cg[s + 1] * ex, ey, sg[s + 1] * ez, 2, 2); V(cg[s] * ex, ey, sg[s] * ez, 2, 2); }
    glColor(shade(c, 7));
    for (int s = 0; s < 8; s++) { V(0, -ey, 0, 2, 2); V(cg[s] * ex, -ey, sg[s] * ez, 2, 2); V(cg[s + 1] * ex, -ey, sg[s + 1] * ez, 2, 2); }
    glEnd();
}
static void wedgeM(float ex, float ey, float ez, u16 c) {
    glBegin(GL_QUADS);
    glColor(shade(c, 15)); V(-ex, ey, -ez, 2, 2); V(ex, ey, -ez, 2, 2); V(ex, -ey, ez, 2, 2); V(-ex, -ey, ez, 2, 2);
    glColor(shade(c, 10)); V(-ex, -ey, -ez, 2, 2); V(-ex, ey, -ez, 2, 2); V(ex, ey, -ez, 2, 2); V(ex, -ey, -ez, 2, 2);
    glColor(shade(c, 7));  V(-ex, -ey, -ez, 2, 2); V(ex, -ey, -ez, 2, 2); V(ex, -ey, ez, 2, 2); V(-ex, -ey, ez, 2, 2);
    glEnd();
    glBegin(GL_TRIANGLES);
    glColor(shade(c, 11)); V(ex, -ey, -ez, 2, 2); V(ex, ey, -ez, 2, 2); V(ex, -ey, ez, 2, 2);
    glColor(shade(c, 8));  V(-ex, -ey, -ez, 2, 2); V(-ex, -ey, ez, 2, 2); V(-ex, ey, -ez, 2, 2);
    glEnd();
}
static void multRot(const float *r) {
    m4x4 m;
    m.m[0] = floattof32(r[0]); m.m[1] = floattof32(r[3]); m.m[2] = floattof32(r[6]); m.m[3] = 0;
    m.m[4] = floattof32(r[1]); m.m[5] = floattof32(r[4]); m.m[6] = floattof32(r[7]); m.m[7] = 0;
    m.m[8] = floattof32(r[2]); m.m[9] = floattof32(r[5]); m.m[10] = floattof32(r[8]); m.m[11] = 0;
    m.m[12] = 0; m.m[13] = 0; m.m[14] = 0; m.m[15] = floattof32(1);
    glMultMatrix4x4(&m);
}

static void drawWorld(float cx, float cy, float cz) {
    int drawn = 0;
    glBindTexture(0, texStud);
    int budget = maxDraw - extraLoad; if (budget < 40) budget = 40;
    float R = viewWin;                                   // how far we look (gl units; 4 per stud... 1 unit = 4 studs)
    for (int pass = 0; pass < 3; pass++) {               // too many parts in range? shrink the radius a bit
        int cnt = 0;
        for (int i = 0; i < nparts; i++) {
            Part *p = &parts[i];
            if (!p->vis || p->hx == 0) continue;
            if (fabsf(p->x - cx) > p->hx + R || fabsf(p->z - cz) > p->hz + R) continue;
            cnt++;
        }
        if (cnt <= budget) break;
        R *= 0.75f;
    }
    for (int i = 0; i < nparts && drawn < budget + 40; i++) {
        Part *p = &parts[i];
        if (!p->vis || p->hx == 0) continue;
        if (fabsf(p->x - cx) > p->hx + R || fabsf(p->z - cz) > p->hz + R) continue;
        if (!p->rotated && p->shape == SH_BLOCK) {
            // big blocks (baseplates, walls) are cut into <=14 unit tiles: vertex coordinates must stay inside +-8
            float x0 = fmaxf(p->x - p->hx, cx - R), x1 = fminf(p->x + p->hx, cx + R);
            float z0 = fmaxf(p->z - p->hz, cz - R), z1 = fminf(p->z + p->hz, cz + R);
            float ly = fmaxf(p->y - p->hy, cy - 7.5f), hy = fminf(p->y + p->hy, cy + 7.5f);
            if (x0 >= x1 || z0 >= z1 || ly >= hy) continue;
            int nx = (int)ceilf((x1 - x0) / 14.0f), nz = (int)ceilf((z1 - z0) / 14.0f);
            if (nx < 1) nx = 1;
            if (nz < 1) nz = 1;
            if (nx > 3) nx = 3;
            if (nz > 3) nz = 3;
            int realTop = hy >= p->y + p->hy - 0.0001f;
            for (int ix = 0; ix < nx; ix++)
                for (int iz = 0; iz < nz; iz++) {
                    float lx = x0 + (x1 - x0) * ix / nx, hx = x0 + (x1 - x0) * (ix + 1) / nx;
                    float lz = z0 + (z1 - z0) * iz / nz, hz = z0 + (z1 - z0) * (iz + 1) / nz;
                    int mask = 0;
                    if (realTop) mask |= 1;
                    if (hz >= p->z + p->hz - 0.0001f) mask |= 2;
                    if (lz <= p->z - p->hz + 0.0001f) mask |= 4;
                    if (hx >= p->x + p->hx - 0.0001f) mask |= 8;
                    if (lx <= p->x - p->hx + 0.0001f) mask |= 16;
                    if (ly <= p->y - p->hy + 0.0001f) mask |= 32;
                    if (!mask) continue;
                    float ou = -1, ov = 0;
                    if (p->stud && cfg.studs) {
                        ou = fmodf(lx * 64.0f, 16.0f); if (ou < 0) ou += 16;
                        ov = fmodf(lz * 64.0f, 16.0f); if (ov < 0) ov += 16;
                    }
                    glPushMatrix();
                    glTranslatef((lx + hx) * 0.5f, (ly + hy) * 0.5f, (lz + hz) * 0.5f);
                    boxM(-(hx - lx) * 0.5f, -(hy - ly) * 0.5f, -(hz - lz) * 0.5f, (hx - lx) * 0.5f, (hy - ly) * 0.5f, (hz - lz) * 0.5f, p->col, mask, ou, ov);
                    glPopMatrix(1);
                    drawn++;
                }
            continue;
        }
        float ex = p->rotated ? p->lhx : p->hx, ey = p->rotated ? p->lhy : p->hy, ez = p->rotated ? p->lhz : p->hz;
        if (ex > 7.4f || ey > 7.4f || ez > 7.4f) continue;
        glPushMatrix();
        glTranslatef(p->x, p->y, p->z);
        if (p->rotated) multRot(p->rot);
        switch (p->shape) {
            case SH_BALL: ballM(ex, ey, ez, p->col); break;
            case SH_CYL: cylM(ex, ey, ez, p->col); break;
            case SH_WEDGE: wedgeM(ex, ey, ez, p->col); break;
            default: boxM(-ex, -ey, -ez, ex, ey, ez, p->col, 63, -1, 0);
        }
        glPopMatrix(1);
        drawn++;
    }
}

typedef struct { float legL, legR, armL, armR, spread, bob; } Pose;
static void limb(float pxv, float pyv, float spread, float swing, u16 c, int hand) {
    glPushMatrix();
    glTranslatef(pxv, pyv, 0);
    glRotatef(spread, 0, 0, 1);
    glRotatef(swing, 1, 0, 0);
    box(-0.125f, -0.5f, -0.125f, 0.125f, 0, 0.125f, c);
    if (hand) box(-0.129f, -0.503f, -0.129f, 0.129f, -0.44f, 0.129f, shade(c, 12));
    glPopMatrix(1);
}
static const char *FACE[8] = {"..........", "..#....#..", "..#....#..", "..#....#..", "..........", ".#......#.", "..######..", ".........."};
static void drawFace(u16 skin) {
    const float cw = 0.03f;
    u16 yel = shade(skin, 13), blk = RGB15(1, 1, 1);
    glBegin(GL_QUADS);
    for (int r = 0; r < 8; r++) {
        float yT = 1.24f - r * cw, yB = yT - cw;
        int c = 0;
        while (c < 10) {
            int bl = FACE[r][c] == '#', c0 = c;
            while (c < 10 && (FACE[r][c] == '#') == bl) c++;
            glColor(bl ? blk : yel);
            float x0 = -0.15f + c0 * cw, x1 = -0.15f + c * cw;
            glVertex3f(x0, yB, 0.15f); glVertex3f(x1, yB, 0.15f); glVertex3f(x1, yT, 0.15f); glVertex3f(x0, yT, 0.15f);
        }
    }
    glEnd();
}
static void drawCharacter(float x, float y, float z, float facing, const Pose *ps) {
    glBindTexture(0, texStud);
    glPushMatrix();
    glTranslatef(x, y + ps->bob, z);
    glRotatef(facing, 0, 1, 0);
    box(-0.25f, 0.5f, -0.125f, 0.25f, 1.0f, 0.125f, limbCol[1]);                                  // torso
    box(-0.253f, 0.497f, -0.128f, 0.253f, 0.56f, 0.128f, shade(limbCol[1], 11));                       // belt shade
    boxM(-0.15f, 1.0f, -0.15f, 0.15f, 1.24f, 0.15f, limbCol[0], 1 | 4 | 8 | 16 | 32, -1, 0);           // head, lower
    box(-0.125f, 1.24f, -0.125f, 0.125f, 1.30f, 0.125f, limbCol[0]);                               // head, rounded top
    box(-0.04f, 1.30f, -0.04f, 0.04f, 1.335f, 0.04f, limbCol[0]);                                  // head stud
    limb(-0.125f, 0.5f, 0, ps->legL, limbCol[4], 0);
    limb(0.125f, 0.5f, 0, ps->legR, limbCol[5], 0);
    limb(-0.375f, 1.0f, -ps->spread, ps->armL, limbCol[2], 1);
    limb(0.375f, 1.0f, ps->spread, ps->armR, limbCol[3], 1);
    glBindTexture(0, 0);
    drawFace(limbCol[0]);
    glPopMatrix(1);
}
static void drawRemotes(void) {
    for (int i = 0; i < MAXRP; i++) {
        RemotePlayer *r = &rp[i];
        if (!r->used || !r->fresh) continue;
        float dx = r->x - px, dz = r->z - pz;
        if (dx * dx + dz * dz > viewWin * viewWin) continue;
        Pose ps; float sw = sinf(r->walk) * 48.0f * r->swing;
        ps.legL = sw; ps.legR = -sw; ps.armL = -sw * 0.9f; ps.armR = sw * 0.9f; ps.spread = 3; ps.bob = fabsf(sinf(r->walk)) * 0.04f * r->swing;
        if (r->st == 2) { ps.armL = ps.armR = -165; ps.legL = -12; ps.legR = 10; ps.spread = 22; }
        else if (r->st == 3) { ps.armL = ps.armR = -25; ps.legL = 18; ps.legR = -14; ps.spread = 55; }
        else if (r->st == 4) { ps.legL = ps.legR = -88; ps.armL = ps.armR = -22; ps.spread = 4; ps.bob = -0.02f; }
        u16 save[6]; memcpy(save, limbCol, sizeof save); memcpy(limbCol, r->col, sizeof save);
        drawCharacter(r->x, r->y, r->z, r->yaw, &ps);
        memcpy(limbCol, save, sizeof save);
    }
}
static void drawParticles(float yaw) {
    glBindTexture(0, 0);
    float rx = cosf(yaw), rz = -sinf(yaw);
    for (int i = 0; i < MAXPT; i++) {
        Particle *q = &pts[i];
        if (q->life <= 0) continue;
        float s = q->size * (q->life > 8 ? 1.0f : q->life / 8.0f);
        glPushMatrix();
        glTranslatef(q->x, q->y, q->z);
        glBegin(GL_QUADS);
        glColor(q->col);
        glVertex3f(-rx * s, -s, -rz * s); glVertex3f(rx * s, -s, rz * s);
        glVertex3f(rx * s, s, rz * s);    glVertex3f(-rx * s, s, -rz * s);
        glEnd();
        glPopMatrix(1);
    }
}

// ---- 2D HUD drawn on the 3D screen in an orthographic pass (16 x 12 units) ----
#define HX(x) (((x) - 128.0f) * 0.03125f)
#define HY(y) (((y) - 96.0f) * 0.03125f)
static float hudZ;
static void hudBegin(void) {
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(-4, 4, 3, -3, 0.1f, 8);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    glBindTexture(0, 0);
    hudZ = -1.0f;
}
static void hq(float x0, float y0, float x1, float y1, u16 c) {
    hudZ += 0.004f;
    float a = HX(x0), b = HY(y0), cc = HX(x1), d = HY(y1);
    glBegin(GL_QUADS); glColor(c);
    glVertex3f(a, b, hudZ); glVertex3f(cc, b, hudZ); glVertex3f(cc, d, hudZ); glVertex3f(a, d, hudZ);
    glEnd();
}
static void hudGrad(float y0, float y1, u16 c0, u16 c1, float z) {
    glBegin(GL_QUADS);
    glColor(c0); glVertex3f(-4, HY(y0), z); glVertex3f(4, HY(y0), z);
    glColor(c1); glVertex3f(4, HY(y1), z); glVertex3f(-4, HY(y1), z);
    glEnd();
}
static void hudText(float x, float y, const char *s, u16 col, float sc) {
    hudZ += 0.004f;
    glBegin(GL_QUADS); glColor(col);
    for (; *s; s++, x += 8 * sc) {
        const u8 *g = FONT[*s & 127];
        for (int r = 0; r < 8; r++) {
            u8 b = g[r]; int c = 0;
            while (c < 8) {
                if (b & (1 << c)) {
                    int c0 = c; while (c < 8 && (b & (1 << c))) c++;
                    float a = HX(x + c0 * sc), d = HX(x + c * sc), e = HY(y + r * sc), f = HY(y + (r + 1) * sc);
                    glVertex3f(a, e, hudZ); glVertex3f(d, e, hudZ); glVertex3f(d, f, hudZ); glVertex3f(a, f, hudZ);
                } else c++;
            }
        }
    }
    glEnd();
}
static void hudCircle(float cx, float cy, float r, u16 c) {
    hudZ += 0.004f;
    glBegin(GL_TRIANGLES); glColor(c);
    for (int i = 0; i < 16; i++) {
        float a0 = i * 0.3927f, a1 = (i + 1) * 0.3927f;
        glVertex3f(HX(cx), HY(cy), hudZ);
        glVertex3f(HX(cx + cosf(a0) * r), HY(cy + sinf(a0) * r), hudZ);
        glVertex3f(HX(cx + cosf(a1) * r), HY(cy + sinf(a1) * r), hudZ);
    }
    glEnd();
}
static void hudQ(float cx, float cy, float k, const float *p, u16 c) {
    hudZ += 0.004f;
    glBegin(GL_QUADS); glColor(c);
    for (int i = 0; i < 4; i++) glVertex3f(HX(cx + (p[i * 2] - 16) * k), HY(cy + (p[i * 2 + 1] - 16) * k), hudZ);
    glEnd();
}
static void hudLogoBW(float cx, float cy, float r) {   // black and white round DSiBlox button
    static const float top[8] = {16, 4, 27, 10, 16, 16, 5, 10};
    static const float left[8] = {5, 10, 16, 16, 16, 29, 5, 23};
    static const float right[8] = {16, 16, 27, 10, 27, 23, 16, 29};
    static const float stud[8] = {16, 7, 21, 9.5f, 16, 12, 11, 9.5f};
    hudCircle(cx, cy, r, RGB15(31, 31, 31));
    hudCircle(cx, cy, r - 1.5f, RGB15(1, 1, 1));
    float k = r * 0.054f;
    hudQ(cx, cy, k, left, RGB15(22, 22, 22));
    hudQ(cx, cy, k, right, RGB15(11, 11, 11));
    hudQ(cx, cy, k, top, RGB15(31, 31, 31));
    hudQ(cx, cy, k, stud, RGB15(14, 14, 14));
}
static void hudTextS(float x, float y, const char *s, u16 col, u16 sh, float sc) { hudText(x + sc, y + sc, s, sh, sc); hudText(x, y, s, col, sc); }
static void hudTextC(float cx, float y, const char *s, u16 col, u16 sh, float sc) { hudTextS(cx - strlen(s) * 4 * sc, y, s, col, sh, sc); }

static void polyQ(float s, float z, const float *pts, u16 c) {   // 4 points in icon pixel space (32x32)
    glColor(c);
    for (int i = 0; i < 4; i++) glVertex3f((pts[i * 2] - 16) / 16.0f * s, (16 - pts[i * 2 + 1]) / 16.0f * s, z);
}
static void drawIcon(float x, float y, float s, float rot, float z) {   // the red block icon, drawn with polygons
    static const float bg[8] = {0, 0, 32, 0, 32, 32, 0, 32};
    static const float top[8] = {16, 4, 27, 10, 16, 16, 5, 10};
    static const float left[8] = {5, 10, 16, 16, 16, 29, 5, 23};
    static const float right[8] = {16, 16, 27, 10, 27, 23, 16, 29};
    static const float stud[8] = {16, 7, 21, 9.5f, 16, 12, 11, 9.5f};
    glBindTexture(0, 0);
    glPushMatrix();
    glTranslatef(x, y, z);
    glRotatef(rot, 0, 1, 0);
    glBegin(GL_QUADS);
    polyQ(s, 0, bg, RGB15(2, 3, 9));
    polyQ(s, 0.05f, left, RGB15(26, 6, 6));
    polyQ(s, 0.05f, right, RGB15(17, 3, 5));
    polyQ(s, 0.05f, top, RGB15(31, 15, 12));
    polyQ(s, 0.10f, stud, RGB15(31, 26, 8));
    glEnd();
    glPopMatrix(1);
}

static int projectTag(float x, float y, float z, float *sx, float *sy) {
    float vx = x - camE[0], vy = y - camE[1], vz = z - camE[2];
    float zc = vx * camF[0] + vy * camF[1] + vz * camF[2];
    if (zc < 0.3f) return 0;
    float k = 137.1f / zc;
    *sx = 128 + (vx * camR[0] + vy * camR[1] + vz * camR[2]) * k;
    *sy = 96 - (vx * camU[0] + vy * camU[1] + vz * camU[2]) * k;
    return *sx > -30 && *sx < 286 && *sy > -10 && *sy < 200;
}
static void drawGameHud(int paused, int fps, int online) {
    hudBegin();
    int nrem = online ? rpCount() : 0, rows = nstats + nrem;
    glPolyFmt(POLY_ALPHA(14) | POLY_CULL_NONE | POLY_ID(2));
    hq(32, 4, 140, 30, RGB15(0, 0, 0));                         // health panel
    hq(148, 4, 252, 20 + rows * 10, RGB15(0, 0, 0));            // player list
    int crow = 0; ChatMsg *show[5];
    for (int m = nchat - 1; m >= 0 && crow < 5; m--)
        if (chatLog[m].age < 700 || chatOpen) show[crow++] = &chatLog[m];
    if (crow) hq(4, 44, 232, 48 + crow * 10, RGB15(0, 0, 0));   // chat window
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(3));
    hudLogoBW(16, 16, 12);
    hudTextS(36, 7, "Health", RGB15(31, 31, 31), RGB15(1, 1, 1), 1);
    hq(36, 18, 136, 26, RGB15(2, 2, 3));
    int hp = (int)plHealth; if (hp < 0) hp = 0; if (hp > 100) hp = 100;
    u16 hc = hp > 60 ? RGB15(8, 26, 8) : hp > 30 ? RGB15(30, 26, 5) : RGB15(29, 7, 6);
    hq(37, 19, 37 + hp * 98 / 100.0f, 25, hc);
    hudTextS(152, 9, online ? myName : "Player", online ? RGB15(31, 28, 8) : RGB15(31, 31, 31), RGB15(1, 1, 1), 1);
    int ry = 21;
    for (int i = 0; i < nstats; i++, ry += 10) {
        hudTextS(152, ry, stats[i].name, RGB15(24, 28, 31), RGB15(1, 1, 1), 1);
        hudTextS(248 - strlen(stats[i].val) * 8, ry, stats[i].val, RGB15(31, 27, 8), RGB15(1, 1, 1), 1);
    }
    for (int i = 0; i < MAXRP; i++)
        if (online && rp[i].used) { hudTextS(152, ry, rp[i].name, RGB15(31, 31, 31), RGB15(1, 1, 1), 1); ry += 10; }
    if (cfg.fps) { char b[16]; snprintf(b, sizeof b, "FPS %d", fps); hudTextS(36, 34, b, RGB15(28, 31, 12), RGB15(1, 1, 1), 1); }
    for (int k = crow - 1, y = 48; k >= 0; k--, y += 10) {          // oldest of the shown messages first
        ChatMsg *c = show[k];
        char ln[40];
        if (c->who[0] == '*') { strncpy(ln, c->text, 29); ln[29] = 0; hudTextS(8, y, ln, RGB15(31, 24, 8), RGB15(1, 1, 1), 1); }
        else {
            snprintf(ln, sizeof ln, "%s:", c->who);
            hudTextS(8, y, ln, RGB15(12, 26, 31), RGB15(1, 1, 1), 1);
            int off = ((int)strlen(c->who) + 2) * 8, room = (232 - 8 - off) / 8;
            char tx[40]; strncpy(tx, c->text, room > 0 && room < 39 ? room : 20); tx[room > 0 && room < 39 ? room : 20] = 0;
            hudTextS(8 + off, y, tx, RGB15(31, 31, 31), RGB15(1, 1, 1), 1);
        }
    }
    if (online)                                                      // name tags above other players
        for (int i = 0; i < MAXRP; i++) {
            RemotePlayer *r = &rp[i]; float sx, sy;
            if (r->used && r->fresh && projectTag(r->x, r->y + 1.5f, r->z, &sx, &sy)) hudTextC(sx, sy - 6, r->name, RGB15(31, 31, 31), RGB15(1, 1, 1), 1);
        }
    if (msgTimer > 0) {
        glPolyFmt(POLY_ALPHA(12) | POLY_CULL_NONE | POLY_ID(4));
        if (msgKind == 1) hq(20, 70, 236, 120, RGB15(0, 0, 0)); else hq(0, 172, 256, 192, RGB15(0, 0, 0));
        glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(5));
        char ln[33]; int len = strlen(msgText);
        if (msgKind == 1) {
            for (int o = 0, row = 0; o < len && row < 4; o += 26, row++) {
                strncpy(ln, msgText + o, 26); ln[26] = 0;
                hudTextC(128, 76 + row * 11, ln, RGB15(31, 31, 31), RGB15(1, 1, 1), 1);
            }
        } else {
            strncpy(ln, msgText, 32); ln[32] = 0;
            hudTextC(128, 178, ln, RGB15(31, 31, 31), RGB15(1, 1, 1), 1);
        }
    }
    if (paused) {
        glPolyFmt(POLY_ALPHA(18) | POLY_CULL_NONE | POLY_ID(7));
        hq(0, 0, 256, 192, RGB15(0, 0, 0));
        glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(8));
        hudTextC(128, 84, "PAUSED", RGB15(31, 31, 31), RGB15(1, 1, 1), 3);
        hudTextC(128, 112, "tap the logo or START to resume", RGB15(24, 28, 31), RGB15(1, 1, 1), 1);
    }
}

// ------------------------------------------------------------- physics ----
// ======================= character controller (Roblox-like numbers) =======================
// units: 1 stud = S gl units.  Walk 16 studs/s, gravity 196.2 studs/s^2, jump power 50.
#define PW    0.22f                       // half width of the body
#define PH    1.25f                       // body height
#define SPD   (16.0f * S / 60.0f)         // per frame at 60 fps
#define GRAV  (196.2f * S / 3600.0f)
#define JUMP  (50.0f * S / 60.0f)
#define STEP  0.30f                       // max auto-climb (1.2 studs)
#define TERM  0.5f
#ifndef AIR_STEP
#define AIR_STEP 0.03f                    // in the air you can only enter what your feet are already above
#endif

static float hvx, hvz;                    // smoothed horizontal velocity
static int   onGround, landT;

static void refreshNear(void) {
    nnear = 0;
    for (int i = 0; i < nparts && nnear < 160; i++) {
        Part *p = &parts[i];
        if (!p->solid) continue;
        if (fabsf(p->x - px) > p->hx + 1.5f || fabsf(p->z - pz) > p->hz + 1.5f ||
            fabsf(p->y - py) > p->hy + 4.0f) continue;
        nearIdx[nnear++] = i;
    }
}
// height of a wedge's slope above world point (x,z); high end is local -z
static float wedgeTopAt(const Part *p, float x, float z) {
    float lz = p->rs * (x - p->x) + p->rc * (z - p->z);
    if (lz < -p->lhz) lz = -p->lhz;
    if (lz > p->lhz) lz = p->lhz;
    return p->y + p->lhy - (lz + p->lhz) / (2 * p->lhz) * 2 * p->lhy;
}
static int overFoot(const Part *p, float x, float z) {
    return x + PW > p->x - p->hx && x - PW < p->x + p->hx && z + PW > p->z - p->hz && z - PW < p->z + p->hz;
}
static int isRamp(const Part *p) { return p->shape == SH_WEDGE && p->yawonly && p->lhz > 0.001f; }

// highest surface under the feet that is not above `limit`
static float supportAt(float x, float z, float limit) {
    float best = -1e9f;
    for (int k = 0; k < nnear; k++) {
        const Part *p = &parts[nearIdx[k]];
        if (!overFoot(p, x, z)) continue;
        float top = isRamp(p) ? wedgeTopAt(p, x, z) : p->y + p->hy;
        if (top <= limit && top > best) best = top;
    }
    return best;
}
// does the body (from y+STEP up to y+PH) run into anything?  low ledges are climbable, not walls
static int blockedS(float x, float y, float z, float step) {
    for (int k = 0; k < nnear; k++) {
        const Part *p = &parts[nearIdx[k]];
        if (!overFoot(p, x, z)) continue;
        float top = p->y + p->hy;
        if (isRamp(p)) {
            top = wedgeTopAt(p, x - PW, z - PW);
            float t2 = wedgeTopAt(p, x + PW, z - PW); if (t2 > top) top = t2;
            t2 = wedgeTopAt(p, x - PW, z + PW); if (t2 > top) top = t2;
            t2 = wedgeTopAt(p, x + PW, z + PW); if (t2 > top) top = t2;
        }
        if (top > y + step && p->y - p->hy < y + PH) return 1;
    }
    return 0;
}
static int blocked(float x, float y, float z) { return blockedS(x, y, z, STEP); }
// if the feet ended up inside something shallow (old bug, spawn, teleport), lift onto its top
static void ejectFromParts(void) {
    float best = -1e9f;
    for (int k = 0; k < nnear; k++) {
        const Part *p = &parts[nearIdx[k]];
        if (!overFoot(p, px, pz)) continue;
        float top = p->y + p->hy;
        if (isRamp(p)) {
            top = wedgeTopAt(p, px - PW, pz - PW);
            float t2 = wedgeTopAt(p, px + PW, pz - PW); if (t2 > top) top = t2;
            t2 = wedgeTopAt(p, px - PW, pz + PW); if (t2 > top) top = t2;
            t2 = wedgeTopAt(p, px + PW, pz + PW); if (t2 > top) top = t2;
        }
        if (top > py + STEP && p->y - p->hy < py - 0.001f && top > best) best = top;
    }
    if (best > -1e8f && best - py <= 1.0f) { py = best; vy = 0; onGround = 1; }
}
// one frame of walking / jumping / falling.  (mx,mz) = unit direction or 0
static void playerStep(float mx, float mz, float spd, int wantJump, float jumpPow) {
    float k = onGround ? 0.55f : 0.35f;
    hvx += (mx * spd - hvx) * k; hvz += (mz * spd - hvz) * k;
    if (fabsf(hvx) < 0.0004f) hvx = 0;
    if (fabsf(hvz) < 0.0004f) hvz = 0;
#ifndef NO_EJECT
    if (blocked(px, py, pz)) ejectFromParts();
#endif
    int emb = blocked(px, py, pz);
    float st = onGround ? STEP : AIR_STEP;
    if (hvx != 0) { if (emb || !blockedS(px + hvx, py, pz, st)) px += hvx; else hvx = 0; }
    if (hvz != 0) { if (emb || !blockedS(px, py, pz + hvz, st)) pz += hvz; else hvz = 0; }

    if (onGround) {
        float h = supportAt(px, pz, py + STEP);
        if (h > -1e8f && h >= py - 0.16f) {
            py = h > py ? fminf(h, py + 0.14f) : h;      // glide up, snap down
            vy = 0;
            if (wantJump) { vy = jumpPow + GRAV * 0.5f; onGround = 0; }
        } else onGround = 0;                             // walked off an edge
    }
    if (!onGround) {
        vy -= GRAV; if (vy < -TERM) vy = -TERM;
        float ny = py + vy;
        if (vy > 0) {
            if (blockedS(px, ny, pz, AIR_STEP)) vy = 0; else py = ny;
        } else {
            float h = supportAt(px, pz, py + 0.02f);
            if (h > -1e8f && ny <= h) { if (vy < -0.12f) landT = 8; py = h; vy = 0; onGround = 1; }
            else py = ny;
        }
    }
}

static void physicsParts(void) {
    static int rr;
    int done = 0;
    for (int k = 0; k < nparts && done < 6; k++) {
        int i = (rr + k) % nparts;
        Part *p = &parts[i];
        if (p->anchored || p->asleep >= 20 || p->hx == 0) continue;
        done++;
        p->vy -= GRAV; if (p->vy < -0.5f) p->vy = -0.5f;
        float ny = p->y + p->vy; int hit = 0;
        for (int j = 0; j < nparts; j++) {
            if (j == i) continue;
            Part *q = &parts[j];
            if (!q->solid) continue;
            if (fabsf(q->x - p->x) >= q->hx + p->hx) continue;
            if (fabsf(q->z - p->z) >= q->hz + p->hz) continue;
            if (fabsf(q->y - ny) < q->hy + p->hy) { hit = 1; break; }
        }
        if (hit) { if (p->vy < 0) p->asleep++; p->vy = 0; } else { p->y = ny; p->asleep = 0; }
    }
    rr = nparts ? (rr + done + 1) % nparts : 0;
}
static void doRespawn(void) {
    px = spawnX; py = spawnY; pz = spawnZ; vy = 0; plHealth = 100; needRespawn = 0; sitting = 0; hvx = hvz = 0; onGround = 0;
    luaFire("__respawned", 0);
}
static void checkTouches(void) {
    for (int i = 0; i < nparts; i++) {
        Part *p = &parts[i];
        if (!p->listen && !p->seat) continue;
        int t = (px + PW + 0.06f > p->x - p->hx && px - PW - 0.06f < p->x + p->hx &&
                 py + PH + 0.06f > p->y - p->hy && py - 0.06f < p->y + p->hy &&
                 pz + PW + 0.06f > p->z - p->hz && pz - PW - 0.06f < p->z + p->hz);
        if (t && !p->touching) {
            if (p->listen) luaFire("__fire", i + 1);
            if (p->seat && !sitting && seatCool <= 0) { sitting = i + 1; px = p->x; pz = p->z; py = p->y + p->hy + 0.02f; vy = 0; }
        }
        if (!t && p->touching && p->listen) luaFire("__leave", i + 1);
        p->touching = t;
    }
}

// ------------------------------------------------------------------ misc ----
static void render3dBase(void) {
    glClearColor(skyR, skyG, skyB, 31);
    glViewport(0, 0, 255, 191);
    glMatrixMode(GL_PROJECTION); glLoadIdentity();
    gluPerspective(70, 256.0f / 192.0f, 0.1f, 60);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    glBindTexture(0, 0);
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(1));
}

static u16 *sfb;
static int subDirty;
static void subFlush(void) { dmaCopy(sbuf, sfb, sizeof sbuf); subDirty = 0; }
static int inRect(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && x < rx + rw && y >= ry && y < ry + rh; }
static float lerp(float a, float b, float t) { return a + (b - a) * t; }

static void renderLoadingTop(const char *name) {
    render3dBase();
    hudBegin(); glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(1));
    hudGrad(0, 192, RGB15(2, 5, 16), RGB15(8, 16, 26), -7.99f);
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(3));
    hudLogoBW(128, 62, 30);
    hudTextC(128, 108, "LOADING", RGB15(31, 31, 31), RGB15(1, 2, 6), 3);
    char nm[32]; strncpy(nm, name, 28); nm[28] = 0;
    char *dot = strrchr(nm, '.'); if (dot && dot != nm) *dot = 0;
    hudTextC(128, 146, nm, RGB15(24, 28, 31), RGB15(1, 2, 6), 1);
    glFlush(0); swiWaitForVBlank();
}

int main(void) {
    videoSetMode(MODE_0_3D);
    videoSetModeSub(MODE_5_2D);
    vramSetBankC(VRAM_C_SUB_BG);
    int sbg = bgInitSub(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
    sfb = bgGetGfxPtr(sbg);
    lcdMainOnTop();
    glInit();
    glEnable(GL_TEXTURE_2D);
    glClearPolyID(63);
    glClearDepth(0x7FFF);
    initTables();
    initTextures();
    setTime(14);
    setBrightness(3, 16);
    keysSetRepeat(18, 6);
    cpuStartTiming(0);

    int fatOk = fatInitDefault();
    if (fatOk) { loadCfg(); applyCfg(); scanFiles(); loadServerIP(); }
    kbBuild();
#ifdef HAVE_DSWIFI
    { int nl = PersonalData->nameLen, k = 0; if (nl > 12) nl = 12;
      for (int i = 0; i < nl; i++) { int c = PersonalData->name[i]; if (c > 32 && c < 127) myName[k++] = (char)c; }
      myName[k] = 0; if (!k) strcpy(myName, "Player"); }
#endif

    int state = 0, sel = 0, frame = 0, mframe = 0, menuDirty = 1;
    float yaw = 0, pitch = 0.5f, facing = 0, walk = 0, scroll = 0, spin = 0, dist = 2.2f, swingAmp = 0, tfacing = 0;
    int menuOpen = 0, sliderRow = -1, wasMenu = 0, fpsFrames = 0, fps = 0;
    u32 lastTick = 0;
    int lastTx = 0, lastTy = 0, blink = -1, dragging = 0, zoomDrag = 0, lastZoomI = -1, menuDrag = 0, menuTy = 0, lastLog = -1, lastHp = -1;
    Pose pose = {0, 0, 0, 0, 0, 0};
    int mpScreen = 0, ipLen = 0, kbShift = 0, kbHot = 0, kbHotT = 0, chatLen = 0, mpLaunch = 0, lastSeq = -1;
    char ipBuf[24] = "", chatBuf[64] = "";
    touchPosition t;

    while (1) {
        scanKeys();
        fpsFrames++;
        { u32 nowT = cpuGetTiming(), el = nowT - lastTick;
          if (el >= BUS_CLOCK / 2) { fps = (int)(((unsigned long long)fpsFrames * BUS_CLOCK + el / 2) / el); fpsFrames = 0; lastTick = nowT; } }
        int down = keysDown(), held = keysHeld(), rep = keysDownRepeat();
        touchRead(&t);

        if (state == 0) {                                  // ================= splash
            int fade = 16 - (frame * 16) / 60;
            setBrightness(3, fade > 0 ? fade : 0);
            spin += 0.03f;
            render3dBase();
            hudBegin(); glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(1));
            hudGrad(0, 192, RGB15(2, 5, 16), RGB15(8, 16, 26), -7.99f);
            render3dBase();
            gluLookAt(0, 0, 6, 0, 0, 0, 0, 1, 0);
            for (int i = 0; i < 5; i++) {
                float a = spin + i * 1.2566f;
                glPushMatrix();
                glTranslatef(cosf(a) * 3.6f, sinf(a * 1.3f) * 2.2f, -2.0f);
                glRotatef(a * 57.3f, 1, 1, 0);
                glBindTexture(0, texStud);
                box(-0.35f, -0.35f, -0.35f, 0.35f, 0.35f, 0.35f, hashColor16(i == 0 ? "a" : i == 1 ? "bb" : i == 2 ? "ccc" : i == 3 ? "dddd" : "eeeee"));
                glPopMatrix(1);
            }
            drawIcon(0, 0.9f, 1.4f, sinf(spin * 2) * 25, 0);
            hudBegin(); glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(3));
            hudTextC(128, 140, "DSiBlox", RGB15(31, 31, 31), RGB15(1, 2, 6), 3);
            if (frame > 60) {
                int b = (frame / 30) & 1;
                if (b != blink || frame == 61) { blink = b; uiSplash(b); subDirty = 1; }
                if ((down & KEY_A) || (down & KEY_TOUCH)) { state = 1; menuDirty = 1; mframe = 0; }
            } else if (frame == 0) { uiSplash(0); subDirty = 1; }
        } else if (state == 1) {                           // ================= menu
            int n = nfiles + 1;
            if (rep & KEY_UP)   { sel = (sel + n - 1) % n; menuDirty = 1; }
            if (rep & KEY_DOWN) { sel = (sel + 1) % n; menuDirty = 1; }
            if (down & KEY_SELECT && fatOk) { scanFiles(); n = nfiles + 1; if (sel >= n) sel = 0; menuDirty = 1; }
            int startMP = 0;
            if ((down & KEY_TOUCH) && inRect(t.px, t.py, 150, 3, 102, 18)) startMP = 1;
            if (startMP || (down & KEY_Y)) { mpStart(); mpScreen = 0; mpDirty = 1; kbHotT = 0; state = 3; continue; }
            int play = (down & KEY_A) || mpLaunch;
            if (down & KEY_TOUCH) { menuDrag = 0; menuTy = t.py; }
            if ((held & KEY_TOUCH) && !menuDrag && abs(t.py - menuTy) > 18) {
                if (t.py < menuTy) sel = (sel + 1) % n; else sel = (sel + n - 1) % n;
                menuTy = t.py; menuDrag = 1; menuDirty = 1;
            }
            if ((keysUp() & KEY_TOUCH) && !menuDrag) {
                int first = menuFirst(sel);
                for (int i = 0; i < 3; i++) {
                    int e = first + i, y = MENU_CARD_Y(i);
                    if (e >= n) break;
                    if (inRect(lastTx, lastTy, 6, y, 244, 42)) {
                        if (e == sel) play = 1; else { sel = e; menuDirty = 1; }
                    }
                }
            }
            if (held & KEY_TOUCH) { lastTx = t.px; lastTy = t.py; }
            if (play) {
                const char *ttl = mpLaunch ? (placeSz > 0 ? placeNm : "Demo World") : entryName(sel);
                strncpy(loadTitle, ttl, 63); loadTitle[63] = 0;
                renderLoadingTop(ttl);
                loadProg("Starting...", 2);
                nparts = 0; nlog = 0;
                if (mpLaunch) {
                    if (placeBuf && placeSz > 0) {
                        placeBuf[placeSz] = 0;
                        strncpy(placeName, placeNm, 63); placeName[63] = 0;
                        freeScripts(); nemit = 0; nmodels = 1; spawnX = 0; spawnY = 5 * S; spawnZ = 0; setTime(14);
                        loadPlaceBuf(placeBuf, placeSz, placeSz);
                    } else { strcpy(placeName, "Demo World"); freeScripts(); defaultWorld(); addLog("Demo world loaded"); }
                    free(placeBuf); placeBuf = NULL; placeSz = 0; placeGot = 0;
                } else if (sel == 0) {
                    strcpy(placeName, "Demo World"); loadProg("Building the world...", 40);
                    freeScripts(); defaultWorld(); addLog("Demo world loaded");
                } else loadPlace(files[sel - 1], fdir[sel - 1]);
                { char sm[40]; snprintf(sm, sizeof sm, "Starting scripts (%d)...", nscripts); loadProg(sm, 95); }
                luaStart();
                loadProg("Ready!", 100);
                px = spawnX; py = spawnY; pz = spawnZ; vy = 0; yaw = 0; pitch = 0.5f; dist = 2.2f;
                plHealth = 100; plWalk = 16; plJump = 50; needRespawn = 0; sitting = 0; seatCool = 0; nstats = 0; jumpReq = 0;
                memcpy(limbCol, LIMB_DEFAULT, sizeof limbCol);
                msgTimer = 0; memset(pts, 0, sizeof pts);
                lastLog = -1; state = 2; frame = 0; swingAmp = 0; landT = 0; onGround = 0; hvx = hvz = 0; menuOpen = 0; wasMenu = 0;
                if (mpLaunch) {
                    mpLaunch = 0; mpStage = MP_ON; pingT = 0;
                    char wm[48]; snprintf(wm, sizeof wm, "Connected to %.28s", srvName); chatAdd("*", wm);
                } else nchat = 0;
                chatOpen = 0; chatLen = 0; chatBuf[0] = 0; extraLoad = 0; lastSeq = -1;
                continue;
            }
            if (menuDirty) { uiMenu(sel, n); subDirty = 1; menuDirty = 0; }

            mframe++;
            scroll += (sel - scroll) * 0.2f;
            render3dBase();
            hudBegin(); glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(1));
            hudGrad(0, 192, RGB15(4, 9, 22), RGB15(11, 20, 30), -7.99f);
            render3dBase();
            gluLookAt(0, 0, 6, 0, 0, 0, 0, 1, 0);
            for (int i = 0; i < n; i++) {
                float dd = i - scroll, ad = fabsf(dd);
                if (ad > 2.6f) continue;
                int isel = (i == sel);
                glPushMatrix();
                glTranslatef(dd * 2.5f, 0.1f, -ad * 0.7f);
                glRotatef(-dd * 22.0f, 0, 1, 0);
                float s = isel ? 1.12f : 0.9f;
                glBegin(GL_QUADS);
                glColor(isel ? RGB15(31, 24, 4) : RGB15(5, 8, 14));
                glVertex3f(-s - 0.07f, 1.1f * s + 0.07f, -0.03f); glVertex3f(s + 0.07f, 1.1f * s + 0.07f, -0.03f);
                glVertex3f(s + 0.07f, -1.1f * s - 0.07f, -0.03f); glVertex3f(-s - 0.07f, -1.1f * s - 0.07f, -0.03f);
                glColor(i == 0 ? RGB15(10, 18, 31) : hashColor16(entryName(i)));
                glVertex3f(-s, 1.1f * s, 0); glVertex3f(s, 1.1f * s, 0); glVertex3f(s, -1.1f * s, 0); glVertex3f(-s, -1.1f * s, 0);
                glEnd();
                drawIcon(0, 0.1f * s, 0.62f * s, isel ? sinf(mframe * 0.06f) * 20 : 0, 0.03f);
                glPopMatrix(1);
            }
            hudBegin(); glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(3));
            hudTextC(128, 10, "DSiBlox", RGB15(31, 31, 31), RGB15(1, 2, 6), 2);
            char nm[32]; strncpy(nm, entryName(sel), 24); nm[24] = 0;
            char *dot = strrchr(nm, '.'); if (dot && sel > 0) *dot = 0;
            hudTextC(128, 156, nm, RGB15(31, 31, 31), RGB15(1, 2, 6), strlen(nm) > 14 ? 1 : 2);
            hudTextC(128, 176, sel == 0 ? "Built-in sample" : "Press A or tap PLAY", RGB15(24, 28, 31), RGB15(1, 2, 6), 1);
        } else if (state == 3) {                           // ================= multiplayer connect
            int click = down & KEY_TOUCH;
            if (mpScreen == 2) {                           // typing the server IP
                if (click) {
                    if (inRect(t.px, t.py, 196, 3, 56, 18)) { mpScreen = 1; mpDirty = 1; }
                    else {
                        int c = kbAt(t.px, t.py, 0);
                        if (c) {
                            kbHot = c; kbHotT = 6; mpDirty = 1;
                            if (c == 8) { if (ipLen) ipBuf[--ipLen] = 0; }
                            else if (c == 13) { if (ipLen >= 7) { strncpy(savedIP, ipBuf, 23); savedIP[23] = 0; mpStartConnect(savedIP); mpScreen = 0; } }
                            else if (((c >= '0' && c <= '9') || c == '.') && ipLen < 15) { ipBuf[ipLen++] = (char)c; ipBuf[ipLen] = 0; }
                        }
                    }
                }
                if (down & KEY_B) { mpScreen = 1; mpDirty = 1; }
            } else {
                if (mpStage != MP_FAIL && mpStage != MP_READY) mpStep();
                if (mpStage == MP_FAIL && mpScreen == 0) { mpScreen = 1; mpDirty = 1; }
                if (click) {
                    if (mpScreen == 0 && inRect(t.px, t.py, 88, 160, 80, 26)) { mpLeave(); state = 1; menuDirty = 1; continue; }
                    if (mpScreen == 1) {
                        if (inRect(t.px, t.py, 4, 164, 78, 24)) { mpStart(); mpScreen = 0; mpDirty = 1; }
                        else if ((mpFail == F_NOSERVER || mpFail == F_CONNECT) && inRect(t.px, t.py, 89, 164, 78, 24)) {
                            strncpy(ipBuf, savedIP, 23); ipBuf[23] = 0; ipLen = (int)strlen(ipBuf); mpScreen = 2; mpDirty = 1;
                        } else if (inRect(t.px, t.py, 174, 164, 78, 24)) { mpLeave(); state = 1; menuDirty = 1; continue; }
                    }
                }
                if (down & KEY_B) { mpLeave(); state = 1; menuDirty = 1; continue; }
                if (mpStage == MP_READY) { mpLaunch = 1; state = 1; continue; }
            }
            if (kbHotT > 0) { kbHotT--; mpDirty = 1; }
            if ((mpDirty && (frame % 3) == 0) || (mpScreen == 0 && (frame % 6) == 0) || (mpScreen == 2 && (frame % 20) == 0)) {
                if (mpScreen == 2) uiIPEntry(ipBuf, kbHotT > 0 ? kbHot : 0, (frame / 20) & 1);
                else if (mpScreen == 1) uiMPFail(mpFail, srvIP[0] ? srvIP : savedIP);
                else uiMPProgress(mpMsg, mpMsg2, mpPct, frame);
                subDirty = 1; mpDirty = 0;
            }
            render3dBase();
            hudBegin(); glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(1));
            hudGrad(0, 192, RGB15(2, 5, 16), RGB15(8, 16, 26), -7.99f);
            glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(3));
            hudLogoBW(128, 58, 28);
            hudTextC(128, 100, "MULTIPLAYER", RGB15(31, 31, 31), RGB15(1, 2, 6), 2);
            hudTextC(128, 134, mpScreen == 1 ? "Not connected" : mpMsg, RGB15(24, 28, 31), RGB15(1, 2, 6), 1);
            if (mpScreen != 1) hudTextC(128, 148, mpMsg2, RGB15(18, 24, 30), RGB15(1, 2, 6), 1);
        } else {                                           // ================= game
            int uiChanged = 0, consumed = 0;
            if (down & KEY_START) { if (chatOpen) chatOpen = 0; else { menuOpen = !menuOpen; if (!menuOpen) saveCfg(); } uiChanged = 1; }
            if ((down & KEY_B) && menuOpen) { menuOpen = 0; uiChanged = 1; saveCfg(); }
            else if ((down & KEY_B) && chatOpen) { chatOpen = 0; uiChanged = 1; }
            if (menuOpen) chatOpen = 0;
            if (chatOpen && (down & KEY_TOUCH)) {          // the on-screen keyboard
                consumed = 1; uiChanged = 1;
                if (t.py < 15) chatOpen = 0;
                else {
                    int c = kbAt(t.px, t.py, kbShift);
                    if (c) {
                        kbHot = c; kbHotT = 6;
                        if (c == 1) kbShift = !kbShift;
                        else if (c == 8) { if (chatLen) chatBuf[--chatLen] = 0; }
                        else if (c == 13) { if (chatLen) { mpSendChat(chatBuf); chatLen = 0; chatBuf[0] = 0; } }
                        else if (chatLen < 60) { chatBuf[chatLen++] = (char)c; chatBuf[chatLen] = 0; kbShift = 0; }
                    }
                }
            }
            if ((down & KEY_TOUCH) && !consumed) {
                lastTx = t.px; lastTy = t.py; uiChanged = 1;
                if (menuOpen) {
                    if (inRect(t.px, t.py, 4, 4, 78, 26)) { menuOpen = 0; chatOpen = 0; saveCfg(); mpLeave(); luaStop(); freeScripts(); state = 1; menuDirty = 1; continue; }
                    if (inRect(t.px, t.py, 89, 4, 78, 26)) { needRespawn = 1; menuOpen = 0; saveCfg(); }
                    if (inRect(t.px, t.py, 174, 4, 78, 26)) { menuOpen = 0; saveCfg(); }
                    int row = (t.py - 48) / 16;
                    if (t.py >= 48 && row >= 0 && row < 8) {
                        if (row < 2) sliderRow = row;
                        else { int *tg[6] = {&cfg.fps, &cfg.coords, &cfg.invert, &cfg.studs, &cfg.shadows, &cfg.particles}; *tg[row - 2] ^= 1; }
                    }
                } else if (inRect(t.px, t.py, 0, 0, 28, 24)) {
                    menuOpen = 1;
                } else {
                    zoomDrag = inRect(t.px, t.py, 220, 48, 26, 48);
                    dragging = !zoomDrag && inRect(t.px, t.py, 6, 44, 244, 56);
                    if (inRect(t.px, t.py, 6, 162, 58, 26)) menuOpen = 1;
                    if (inRect(t.px, t.py, 68, 162, 80, 26)) needRespawn = 1;
                    if (inRect(t.px, t.py, 152, 162, 98, 26)) {
                        if (mpStage == MP_ON) { chatOpen = 1; kbShift = 0; } else addLog("Chat needs Multiplayer");
                    }
                }
            }
            if (menuOpen && (held & KEY_TOUCH) && sliderRow >= 0) {
                int mx_ = sliderRow == 0 ? 10 : 5;
                int v = 1 + (int)(((t.px - 160) * (mx_ - 1)) / 70.0f + 0.5f);
                if (v < 1) v = 1;
                if (v > mx_) v = mx_;
                int *tgt = sliderRow == 0 ? &cfg.sens : &cfg.view;
                if (*tgt != v) { *tgt = v; applyCfg(); uiChanged = 1; }
            }
            if (!(held & KEY_TOUCH)) { dragging = 0; zoomDrag = 0; sliderRow = -1; }
            if (!menuOpen) {
                if ((held & KEY_TOUCH) && zoomDrag) {
                    float q = (t.py - 60) / 24.0f; if (q < 0) q = 0; if (q > 1) q = 1;
                    dist = 1.2f + q * 3.8f;
                }
                if ((held & KEY_TOUCH) && dragging) {
                    float sm = cfg.sens / 5.0f;
                    yaw -= (t.px - lastTx) * 0.02f * sm; pitch += (t.py - lastTy) * 0.015f * sm * (cfg.invert ? -1 : 1);
                    lastTx = t.px; lastTy = t.py;
                }
                if (held & KEY_L) yaw += 0.05f * (cfg.sens / 5.0f);
                if (held & KEY_R) yaw -= 0.05f * (cfg.sens / 5.0f);
                if (held & KEY_X) { dist -= 0.04f; if (dist < 1.2f) dist = 1.2f; }
                if (held & KEY_Y) { dist += 0.04f; if (dist > 5) dist = 5; }
            }
            if (pitch < -0.1f) pitch = -0.1f;
            if (pitch > 1.3f)  pitch = 1.3f;

            float fwd = 0, str = 0;
            if (!menuOpen) {
                if (held & KEY_UP)    fwd += 1;
                if (held & KEY_DOWN)  fwd -= 1;
                if (held & KEY_RIGHT) str += 1;
                if (held & KEY_LEFT)  str -= 1;
            }
            float sy = sinf(yaw), cy = cosf(yaw);
            float mx = -sy * fwd + cy * str, mz = -cy * fwd - sy * str;
            float ml = sqrtf(mx * mx + mz * mz);
            if (seatCool > 0) seatCool--;

            if (!menuOpen) {
                refreshNear();
                if (sitting) {
                    if ((down & KEY_A) || ml > 0) { sitting = 0; vy = JUMP * 0.8f; seatCool = 60; onGround = 0; hvx = hvz = 0; }
                } else {
                    if (ml > 0) { mx /= ml; mz /= ml; tfacing = atan2f(mx, mz) * 57.2958f; } else { mx = 0; mz = 0; }
                    playerStep(mx, mz, SPD * (plWalk / 16.0f), (held & KEY_A) || jumpReq, JUMP * (plJump / 50.0f));
                    jumpReq = 0;
                }

                physicsParts();
                checkTouches();
                updateEffects();
                luaTick();
                if (msgTimer > 0) msgTimer--;
                if (py < -40 || (down & KEY_SELECT)) needRespawn = 1;
                if (needRespawn) doRespawn();

                // ---- animation ----
                float df = tfacing - facing; while (df > 180) df -= 360; while (df < -180) df += 360;
                facing += df * 0.3f;
                float moving = (ml > 0 && !sitting) ? 1.0f : 0.0f;
                swingAmp = lerp(swingAmp, moving, 0.25f);
                walk += 0.32f * swingAmp * (plWalk / 16.0f);
                float sw = sinf(walk) * 48.0f * swingAmp;
                float tLegL = sw, tLegR = -sw, tArmL = -sw * 0.9f, tArmR = sw * 0.9f, tSpread = 2, tBob = fabsf(sinf(walk)) * 0.04f * swingAmp;
                float br = sinf(frame * 0.07f);
                if (swingAmp < 0.2f) { tArmL = tArmR = 0; tSpread = 3 + br * 2.5f; tBob = br * 0.008f; }
                if (sitting) { tLegL = tLegR = -88; tArmL = tArmR = -22; tSpread = 4; tBob = -0.02f; }
                else if (!onGround) {
                    if (vy > 0) { tArmL = tArmR = -165; tLegL = -12; tLegR = 10; tSpread = 22; }
                    else { tArmL = tArmR = -25; tLegL = 18; tLegR = -14; tSpread = 55; }
                } else if (landT > 0) { landT--; tBob = -0.07f; tLegL = tLegR = -10; }
                float k = 0.35f;
                pose.legL = lerp(pose.legL, tLegL, k); pose.legR = lerp(pose.legR, tLegR, k);
                pose.armL = lerp(pose.armL, tArmL, k); pose.armR = lerp(pose.armR, tArmR, k);
                pose.spread = lerp(pose.spread, tSpread, k); pose.bob = lerp(pose.bob, tBob, 0.4f);
            }

            if (mpStage == MP_ON) {
                mpStep();
                if ((frame % 6) == 0) { int st = sitting ? 4 : !onGround ? (vy > 0 ? 2 : 3) : (ml > 0 ? 1 : 0); mpSendState(px, py, pz, facing, st); }
            }
            if (mpLost) { mpLost = 0; addLog("Lost server connection"); chatOpen = 0; }
            for (int i = 0; i < nchat; i++) if (chatLog[i].age < 20000) chatLog[i].age++;
            extraLoad = (mpStage == MP_ON) ? 16 * rpCount() : 0;

            // ---- render ----
            float cx = px + sy * cosf(pitch) * dist;
            float cyy = py + 0.8f + sinf(pitch) * dist;
            float cz = pz + cy * cosf(pitch) * dist;
            {   // camera basis, used to put name tags above other players
                float fx = px - cx, fy = py + 0.7f - cyy, fz = pz - cz, fl = sqrtf(fx * fx + fy * fy + fz * fz);
                if (fl < 0.001f) fl = 1;
                camF[0] = fx / fl; camF[1] = fy / fl; camF[2] = fz / fl;
                float rx = -camF[2], rz = camF[0], rl = sqrtf(rx * rx + rz * rz);
                if (rl < 0.001f) rl = 1;
                camR[0] = rx / rl; camR[1] = 0; camR[2] = rz / rl;
                camU[0] = camR[1] * camF[2] - camR[2] * camF[1];
                camU[1] = camR[2] * camF[0] - camR[0] * camF[2];
                camU[2] = camR[0] * camF[1] - camR[1] * camF[0];
                camE[0] = cx; camE[1] = cyy; camE[2] = cz;
            }
            render3dBase();
            gluLookAt(cx, cyy, cz, px, py + 0.7f, pz, 0, 1, 0);
            drawWorld(px, py, pz);
            if (cfg.shadows && onGround && !sitting) {
                glBindTexture(0, 0);
                glPolyFmt(POLY_ALPHA(12) | POLY_CULL_NONE | POLY_ID(6));
                glPushMatrix(); glTranslatef(px, py + 0.012f, pz);
                glBegin(GL_QUADS); glColor(RGB15(0, 0, 0));
                glVertex3f(-0.3f, 0, -0.3f); glVertex3f(0.3f, 0, -0.3f); glVertex3f(0.3f, 0, 0.3f); glVertex3f(-0.3f, 0, 0.3f);
                glEnd(); glPopMatrix(1);
                glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(1));
            }
            drawCharacter(px, py, pz, facing, &pose);
            if (mpStage == MP_ON) drawRemotes();
            if (cfg.particles) drawParticles(yaw);
            drawGameHud(menuOpen, fps, mpStage == MP_ON);

            int zi = (int)(dist * 10);
            int online = (mpStage == MP_ON) ? rpCount() + 1 : -1;
            int mode = menuOpen ? 1 : chatOpen ? 2 : 0;
            if (mode == 1) {
                if (uiChanged || wasMenu != 1) { uiPause(); subDirty = 1; }
            } else if (mode == 2) {
                if (kbHotT > 0) { kbHotT--; uiChanged = 1; }
                if (uiChanged || wasMenu != 2 || chatSeq != lastSeq || (frame % 20) == 0) {
                    uiChat(chatBuf, kbShift, kbHotT > 0 ? kbHot : 0, (frame / 20) & 1, srvName, online > 0 ? online : 1);
                    subDirty = 1; lastSeq = chatSeq;
                }
            } else if (wasMenu != 0 || (frame % 20) == 0 || nlog != lastLog || (int)plHealth != lastHp || zi != lastZoomI || (down & KEY_TOUCH)) {
                uiGame(nlog, dist, online); subDirty = 1; lastLog = nlog; lastHp = (int)plHealth; lastZoomI = zi;
            }
            wasMenu = mode;
        }

        glFlush(0);
        swiWaitForVBlank();
        if (subDirty) subFlush();
        frame++;
    }
    return 0;
}
