// Roroblox DSi - a tiny Roblox-like place viewer for Nintendo DS/DSi (libnds)
// Put your places in  /Roroblox/  on the SD card (.rbxl / .rbxlx).
//
// Menu : UP/DOWN pick a place, A load it
// Game : D-PAD move, A jump, drag stylus on bottom screen = camera,
//        L/R rotate camera, START back to menu, SELECT respawn
#include <nds.h>
#include <fat.h>
#include <dirent.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <ctype.h>

#define S        0.25f      // 1 stud = 0.25 GL units
#define MAXP     1024       // max parts kept in memory
#define MAXF     64         // max places listed in the menu
#define MAXLOG   9
#define MAXDRAW  170        // DS limit ~6144 vertices per frame
#define WIN      7.5f       // GL vertex range is +-8, so big parts get clipped to a window
#define MAXREAD  (1536*1024)

typedef struct { float x, y, z, hx, hy, hz; u16 col; } Part;
static Part parts[MAXP];
static int  nparts;
static char files[MAXF][64];
static int  nfiles;
static char logbuf[MAXLOG][32];
static int  nlog;
static float spawnX = 0, spawnY = 5 * S, spawnZ = 0;
static char placeName[64];

static void addLog(const char *m) {
    if (nlog == MAXLOG) { memmove(logbuf[0], logbuf[1], 32 * (MAXLOG - 1)); nlog--; }
    strncpy(logbuf[nlog], m, 31); logbuf[nlog][31] = 0; nlog++;
}

// ---------------------------------------------------------------- world ----
static void addPart(float x, float y, float z, float sx, float sy, float sz, u16 col) {
    if (nparts >= MAXP) return;
    Part *p = &parts[nparts++];
    p->x = x * S; p->y = y * S; p->z = z * S;
    p->hx = sx * S * 0.5f; p->hy = sy * S * 0.5f; p->hz = sz * S * 0.5f;
    p->col = col;
}

static void defaultWorld(void) {
    nparts = 0;
    addPart(0, -2, 0, 512, 4, 512, RGB15(10, 20, 8));
    for (int i = 0; i < 8; i++)
        addPart(14 + i * 4, 1 + i * 2, 0, 4, 2 + i * 4, 8, RGB15(20 - i, 8 + i * 2, 25));
    addPart(-20, 3, 10, 10, 6, 10, RGB15(31, 12, 6));
    addPart(-20, 9, 10, 4, 6, 4, RGB15(31, 25, 4));
    spawnX = 0; spawnY = 5 * S; spawnZ = 0;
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
    mkdir("/Roroblox", 0777);
    DIR *d = opendir("/Roroblox");
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && nfiles < MAXF) {
        if (e->d_type == DT_DIR) continue;
        if (isPlace(e->d_name)) { strncpy(files[nfiles], e->d_name, 63); files[nfiles][63] = 0; nfiles++; }
    }
    closedir(d);
}

// ---- XML (.rbxlx / text .rbxl) parsing: reads Part-like items -------------
static const char *findIn(const char *p, const char *end, const char *key) {
    const char *r = strstr(p, key);
    return (r && r < end) ? r : NULL;
}
static float tagF(const char *p, const char *end, const char *tag) {
    const char *r = findIn(p, end, tag);
    return r ? (float)atof(r + strlen(tag)) : 0;
}

static void parseXml(const char *buf) {
    const char *p = buf;
    while (nparts < MAXP) {
        const char *it = strstr(p, "<Item class=\"");
        if (!it) break;
        const char *cls = it + 13;
        const char *pe = strstr(it, "</Properties>");
        if (!pe) break;
        int isPart = !strncmp(cls, "Part\"", 5) || !strncmp(cls, "SpawnLocation\"", 14) ||
                     !strncmp(cls, "WedgePart\"", 10) || !strncmp(cls, "MeshPart\"", 9) ||
                     !strncmp(cls, "TrussPart\"", 10);
        if (isPart) {
            const char *s = findIn(it, pe, "name=\"size\"");
            if (!s) s = findIn(it, pe, "name=\"Size\"");
            const char *c = findIn(it, pe, "name=\"CFrame\"");
            if (s && c) {
                float sx = tagF(s, pe, "<X>"), sy = tagF(s, pe, "<Y>"), sz = tagF(s, pe, "<Z>");
                float x = tagF(c, pe, "<X>"), y = tagF(c, pe, "<Y>"), z = tagF(c, pe, "<Z>");
                float r00 = tagF(c, pe, "<R00>"), r01 = tagF(c, pe, "<R01>"), r02 = tagF(c, pe, "<R02>");
                // crude rotation support: snap to 90 degree turns
                if (fabsf(r00) < 0.5f && fabsf(r02) > 0.5f) { float t = sx; sx = sz; sz = t; }
                else if (fabsf(r00) < 0.5f && fabsf(r01) > 0.5f) { float t = sx; sx = sy; sy = t; }
                u16 col = RGB15(18, 18, 18);
                const char *k = findIn(it, pe, "name=\"Color3uint8\"");
                if (k) {
                    k = strchr(k, '>');
                    if (k) {
                        unsigned long v = strtoul(k + 1, NULL, 10);
                        col = RGB15((v >> 19) & 31, (v >> 11) & 31, (v >> 3) & 31);
                    }
                }
                if (sx > 0.2f || sy > 0.2f || sz > 0.2f) {
                    addPart(x, y, z, sx, sy, sz, col);
                    if (!strncmp(cls, "SpawnLocation\"", 14)) {
                        spawnX = x * S; spawnY = (y + sy * 0.5f + 3) * S; spawnZ = z * S;
                    }
                }
            }
        }
        p = pe + 13;
    }
}

static void loadPlace(const char *name) {
    char path[128];
    snprintf(path, sizeof path, "/Roroblox/%s", name);
    strncpy(placeName, name, 63); placeName[63] = 0;
    nparts = 0; nlog = 0;
    spawnX = 0; spawnY = 5 * S; spawnZ = 0;
    FILE *f = fopen(path, "rb");
    if (!f) { addLog("Cannot open file"); defaultWorld(); return; }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    long rd = sz > MAXREAD ? MAXREAD : sz;
    char *buf = (char *)malloc(rd + 1);
    if (!buf) { fclose(f); addLog("Out of memory"); defaultWorld(); return; }
    rd = fread(buf, 1, rd, f); buf[rd] = 0; fclose(f);
    if (sz > MAXREAD) addLog("File big: read first 1.5MB");

    if (!strncmp(buf, "<roblox!", 8)) {
        addLog("Binary .rbxl detected");
        addLog("Binary parser: todo, using");
        addLog("placeholder world.");
        defaultWorld();
    } else {
        parseXml(buf);
        char m[32]; snprintf(m, 32, "Loaded %d parts", nparts); addLog(m);
        if (nparts == 0) { addLog("No parts found"); defaultWorld(); }
    }
    free(buf);
}

// ------------------------------------------------------------- drawing ----
static u16 shade(u16 c, int f) {
    int r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    return RGB15((r * f) >> 4, (g * f) >> 4, (b * f) >> 4);
}

// box in local coords (must stay inside +-8)
static void box(float x0, float y0, float z0, float x1, float y1, float z1, u16 c) {
    glBegin(GL_QUADS);
    glColor(shade(c, 16)); // top
    glVertex3f(x0, y1, z0); glVertex3f(x0, y1, z1); glVertex3f(x1, y1, z1); glVertex3f(x1, y1, z0);
    glColor(shade(c, 13)); // +z
    glVertex3f(x0, y0, z1); glVertex3f(x1, y0, z1); glVertex3f(x1, y1, z1); glVertex3f(x0, y1, z1);
    glColor(shade(c, 10)); // -z
    glVertex3f(x0, y0, z0); glVertex3f(x0, y1, z0); glVertex3f(x1, y1, z0); glVertex3f(x1, y0, z0);
    glColor(shade(c, 11)); // +x
    glVertex3f(x1, y0, z0); glVertex3f(x1, y1, z0); glVertex3f(x1, y1, z1); glVertex3f(x1, y0, z1);
    glColor(shade(c, 8));  // -x
    glVertex3f(x0, y0, z0); glVertex3f(x0, y0, z1); glVertex3f(x0, y1, z1); glVertex3f(x0, y1, z0);
    glEnd();
}

static void drawWorld(float cx, float cy, float cz) {
    int drawn = 0;
    for (int i = 0; i < nparts && drawn < MAXDRAW; i++) {
        Part *p = &parts[i];
        float lx = fmaxf(p->x - p->hx, cx - WIN), hx = fminf(p->x + p->hx, cx + WIN);
        float ly = fmaxf(p->y - p->hy, cy - WIN), hy = fminf(p->y + p->hy, cy + WIN);
        float lz = fmaxf(p->z - p->hz, cz - WIN), hz = fminf(p->z + p->hz, cz + WIN);
        if (lx >= hx || ly >= hy || lz >= hz) continue;
        glPushMatrix();
        glTranslatef((lx + hx) * 0.5f, (ly + hy) * 0.5f, (lz + hz) * 0.5f);
        float ex = (hx - lx) * 0.5f, ey = (hy - ly) * 0.5f, ez = (hz - lz) * 0.5f;
        box(-ex, -ey, -ez, ex, ey, ez, p->col);
        glPopMatrix(1);
        drawn++;
    }
}

static void drawCharacter(float x, float y, float z, float facing, float swing) {
    glPushMatrix();
    glTranslatef(x, y, z);
    glRotatef(facing, 0, 1, 0);
    box(-0.25f, 0.5f, -0.125f, 0.25f, 1.0f, 0.125f, RGB15(5, 12, 31));      // torso
    box(-0.15f, 1.0f, -0.15f, 0.15f, 1.3f, 0.15f, RGB15(31, 27, 6));       // head
    box(-0.09f, 1.08f, 0.15f, 0.09f, 1.18f, 0.165f, RGB15(2, 2, 2));        // face
    for (int s = -1; s <= 1; s += 2) {
        glPushMatrix();                                                      // leg
        glTranslatef(0.125f * s, 0.5f, 0);
        glRotatef(swing * s, 1, 0, 0);
        box(-0.125f, -0.5f, -0.125f, 0.125f, 0, 0.125f, RGB15(6, 22, 8));
        glPopMatrix(1);
        glPushMatrix();                                                      // arm
        glTranslatef(0.375f * s, 1.0f, 0);
        glRotatef(-swing * s, 1, 0, 0);
        box(-0.125f, -0.5f, -0.125f, 0.125f, 0, 0.125f, RGB15(31, 27, 6));
        glPopMatrix(1);
    }
    glPopMatrix(1);
}

// ------------------------------------------------------------- physics ----
#define PW    0.22f
#define PH    1.25f
#define SPD   0.07f
#define GRAV  0.0136f
#define JUMP  0.21f
#define STEP  0.30f

static int hits(float x, float y, float z) {
    for (int i = 0; i < nparts; i++) {
        Part *p = &parts[i];
        if (x + PW > p->x - p->hx && x - PW < p->x + p->hx &&
            y + PH > p->y - p->hy && y < p->y + p->hy &&
            z + PW > p->z - p->hz && z - PW < p->z + p->hz) return 1;
    }
    return 0;
}

// ------------------------------------------------------------------ UI ----
static void drawBottomHud(float px, float py, float pz) {
    iprintf("\x1b[0;0H");
    iprintf("%-31.31s\n", placeName);
    iprintf("parts %-4d x%-4d y%-4d z%-4d \n", nparts, (int)(px / S), (int)(py / S), (int)(pz / S));
    iprintf("-------------------------------\n");
    iprintf("%-31s\n", "Drag stylus here: camera");
    iprintf("-------------------------------\n");
    iprintf("%-31s\n", "OUTPUT:");
    for (int i = 0; i < MAXLOG; i++) iprintf("%-31.31s\n", i < nlog ? logbuf[i] : "");
    iprintf("-------------------------------\n");
    iprintf("%-31s\n", "DPAD move  A jump  L/R turn");
    iprintf("%-31s\n", "SELECT respawn  START menu");
}

static void render3dBase(void) {
    glViewport(0, 0, 255, 191);
    glMatrixMode(GL_PROJECTION); glLoadIdentity();
    gluPerspective(70, 256.0f / 192.0f, 0.1f, 60);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
}

int main(void) {
    videoSetMode(MODE_0_3D);
    lcdMainOnTop();
    glInit();
    glClearColor(12, 22, 31, 31);
    glClearPolyID(63);
    glClearDepth(0x7FFF);
    consoleDemoInit();   // bottom screen = text output + touch camera

    int fatOk = fatInitDefault();
    if (fatOk) scanFiles();

    int state = 0, sel = 0, frame = 0;   // 0 menu, 1 game
    float px = 0, py = 0, pz = 0, vy = 0, yaw = 0, pitch = 0.5f, facing = 0, walk = 0, spin = 0;
    int onGround = 0, lastTx = 0, lastTy = 0;
    touchPosition t;

    while (1) {
        scanKeys();
        int down = keysDown(), held = keysHeld();
        touchRead(&t);

        if (state == 0) {
            if (down & KEY_UP)   sel = (sel + nfiles - 1) % (nfiles ? nfiles : 1);
            if (down & KEY_DOWN) sel = (sel + 1) % (nfiles ? nfiles : 1);
            if (down & KEY_A) {
                if (nfiles) loadPlace(files[sel]);
                else { strcpy(placeName, "Built-in demo"); nlog = 0; defaultWorld(); addLog("Demo world (no places)"); }
                px = spawnX; py = spawnY; pz = spawnZ; vy = 0; yaw = 0; pitch = 0.5f;
                consoleClear();
                state = 1;
            }
            if (down & KEY_SELECT && fatOk) scanFiles();

            if ((frame % 10) == 0 || (down & (KEY_UP | KEY_DOWN | KEY_SELECT))) {
                consoleClear();
                iprintf("   RORO BLOX  for DSi\n");
                iprintf("-------------------------------\n");
                if (!fatOk) iprintf("SD card not found!\n");
                else if (!nfiles) iprintf("No places in /Roroblox\nPut .rbxl/.rbxlx there\nA = built-in demo\n");
                int first = sel > 12 ? sel - 12 : 0;
                for (int i = first; i < nfiles && i < first + 14; i++)
                    iprintf("%c %-29.29s\n", i == sel ? '>' : ' ', files[i]);
                iprintf("\x1b[21;0HUP/DOWN pick  A play\nSELECT rescan folder");
            }
            // spinning cube on top screen
            spin += 1.5f;
            render3dBase();
            gluLookAt(0, 1.5f, 5, 0, 0, 0, 0, 1, 0);
            glRotatef(spin, 0, 1, 0);
            glRotatef(20, 1, 0, 0);
            box(-1, -1, -1, 1, 1, 1, RGB15(31, 8, 8));
        } else {
            // ---- camera input ----
            if (down & KEY_TOUCH) { lastTx = t.px; lastTy = t.py; }
            if (held & KEY_TOUCH) {
                yaw   -= (t.px - lastTx) * 0.02f;
                pitch += (t.py - lastTy) * 0.015f;
                lastTx = t.px; lastTy = t.py;
            }
            if (held & KEY_L) yaw += 0.05f;
            if (held & KEY_R) yaw -= 0.05f;
            if (pitch < -0.1f) pitch = -0.1f;
            if (pitch > 1.3f)  pitch = 1.3f;

            // ---- movement ----
            float fwd = 0, str = 0;
            if (held & KEY_UP)    fwd += 1;
            if (held & KEY_DOWN)  fwd -= 1;
            if (held & KEY_RIGHT) str += 1;
            if (held & KEY_LEFT)  str -= 1;
            float sy = sinf(yaw), cy = cosf(yaw);
            float mx = -sy * fwd + cy * str, mz = -cy * fwd - sy * str;
            float ml = sqrtf(mx * mx + mz * mz);
            if (ml > 0) {
                mx /= ml; mz /= ml;
                facing = atan2f(mx, mz) * 57.2958f;
                walk += 0.35f;
            } else walk = 0;
            float dx = mx * SPD, dz = mz * SPD;

            if (dx != 0) {
                float nx = px + dx;
                if (!hits(nx, py, pz)) px = nx;
                else if (onGround && !hits(nx, py + STEP, pz)) { px = nx; py += STEP; }
            }
            if (dz != 0) {
                float nz = pz + dz;
                if (!hits(px, py, nz)) pz = nz;
                else if (onGround && !hits(px, py + STEP, nz)) { pz = nz; py += STEP; }
            }
            if ((held & KEY_A) && onGround) { vy = JUMP; onGround = 0; }
            vy -= GRAV; if (vy < -0.5f) vy = -0.5f;
            float ny = py + vy;
            if (!hits(px, ny, pz)) { py = ny; onGround = 0; }
            else { if (vy < 0) onGround = 1; vy = 0; }

            if (py < -40 || (down & KEY_SELECT)) { px = spawnX; py = spawnY; pz = spawnZ; vy = 0; }
            if (down & KEY_START) { state = 1 - 1; consoleClear(); frame = 0; continue; }

            // ---- render ----
            float dist = 2.2f;
            float cx = px + sy * cosf(pitch) * dist;
            float cyy = py + 0.8f + sinf(pitch) * dist;
            float cz = pz + cy * cosf(pitch) * dist;
            render3dBase();
            gluLookAt(cx, cyy, cz, px, py + 0.7f, pz, 0, 1, 0);
            glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE);
            drawWorld(px, py, pz);
            float swing = onGround ? sinf(walk) * 45 : 40;
            drawCharacter(px, py, pz, facing, swing);

            if ((frame % 8) == 0) drawBottomHud(px, py, pz);
        }

        glFlush(0);
        swiWaitForVBlank();
        frame++;
    }
    return 0;
}
