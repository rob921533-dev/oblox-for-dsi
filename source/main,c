// Roroblox DSi v2 - tiny Roblox-like place player for Nintendo DS/DSi (libnds + Lua)
// Put your places in  /Roroblox/  on the SD card (.rbxlx recommended, .rbxl XML ok).
//
// Splash : touch the screen or press A
// Menu   : UP/DOWN or tap a game, A / tap again = play, SELECT = rescan folder
// Game   : D-PAD move, A jump, drag stylus on bottom screen = camera,
//          L/R rotate camera, SELECT respawn, START back to menu
#include <nds.h>
#include <fat.h>
#include <dirent.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <ctype.h>
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"

#define S        0.25f      // 1 stud = 0.25 GL units
#define MAXP     800        // max parts kept in memory
#define MAXF     64         // max places listed in the menu
#define MAXS     12         // max scripts
#define MAXSRC   6000       // max bytes per script
#define MAXLOG   9
#define MAXDRAW  170        // DS limit ~6144 vertices per frame
#define WIN      7.5f       // GL vertex range is +-8, so big parts get clipped to a window
#define MAXREAD  (1536*1024)

typedef struct {
    float x, y, z, hx, hy, hz, trans;
    u16 col; u8 solid, vis, listen, touching;
    char name[24];
} Part;
typedef struct { char *src; int part; } Script;

static Part parts[MAXP];
static int  nparts;
static Script scripts[MAXS];
static int  nscripts;
static char files[MAXF][64];
static int  nfiles;
static char logbuf[MAXLOG][32];
static int  nlog;
static float spawnX = 0, spawnY = 5 * S, spawnZ = 0;
static char placeName[64];

// player state (globals so Lua can reach it)
static float px, py, pz, vy;
static float plHealth = 100, plWalk = 16, plJump = 50;
static int   needRespawn;
static int   nearIdx[160], nnear;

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
static u16 texbuf[1024];
static int texId;

static void initTexture(void) {
    vramSetBankA(VRAM_A_TEXTURE);
    for (int i = 0; i < 1024; i++) {
        u8 b = ICON_PIX[i >> 1];
        int ix = (i & 1) ? (b & 15) : (b >> 4);
        texbuf[i] = ICON_PAL[ix] | 0x8000;
    }
    glGenTextures(1, &texId);
    glBindTexture(0, texId);
    glTexImage2D(0, 0, GL_RGB, TEXTURE_SIZE_32, TEXTURE_SIZE_32, 0, TEXGEN_TEXCOORD, texbuf);
    glBindTexture(0, 0);
}

// ---------------------------------------------------------------- world ----
static int addPart(float x, float y, float z, float sx, float sy, float sz, u16 col) {
    if (nparts >= MAXP) return -1;
    Part *p = &parts[nparts];
    memset(p, 0, sizeof *p);
    p->x = x * S; p->y = y * S; p->z = z * S;
    p->hx = sx * S * 0.5f; p->hy = sy * S * 0.5f; p->hz = sz * S * 0.5f;
    p->col = col; p->solid = 1; p->vis = 1;
    strcpy(p->name, "Part");
    return nparts++;
}

static void freeScripts(void) {
    for (int i = 0; i < nscripts; i++) free(scripts[i].src);
    nscripts = 0;
}

static void defaultWorld(void) {
    nparts = 0;
    int b = addPart(0, -2, 0, 512, 4, 512, RGB15(10, 20, 8)); if (b >= 0) strcpy(parts[b].name, "Baseplate");
    for (int i = 0; i < 8; i++)
        addPart(14 + i * 4, 1 + i * 2, 0, 4, 2 + i * 4, 8, RGB15(20 - i, 8 + i * 2, 25));
    addPart(-20, 3, 10, 10, 6, 10, RGB15(31, 12, 6));
    addPart(-20, 9, 10, 4, 6, 4, RGB15(31, 25, 4));
    int l = addPart(0, 0.5f, -14, 12, 1, 6, RGB15(31, 4, 2));
    if (l >= 0) strcpy(parts[l].name, "Lava");
    spawnX = 0; spawnY = 5 * S; spawnZ = 0;
    // demo script: lava kills you, color cycles
    if (nscripts < MAXS) {
        const char *d =
            "local lava = workspace.Lava\n"
            "lava.Touched:Connect(function(hit)\n"
            "  local h = hit.Parent:FindFirstChild('Humanoid')\n"
            "  if h then print('Ouch! lava'); h.Health = 0 end\n"
            "end)\n"
            "local t = 0\n"
            "while true do\n"
            "  t = t + 1\n"
            "  lava.Color = Color3.fromRGB(255, 60 + (t % 4) * 30, 0)\n"
            "  wait(0.3)\n"
            "end\n";
        scripts[nscripts].src = strdup(d); scripts[nscripts].part = -1; nscripts++;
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

// ---- XML (.rbxlx / text .rbxl) parsing: parts, colors, names, scripts -----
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

static void parseXml(const char *buf) {
    const char *p = buf;
    int stack[64], d = 0;
    while (1) {
        const char *it = strstr(p, "<Item class=\"");
        const char *cl = strstr(p, "</Item>");
        if (!it && !cl) break;
        if (cl && (!it || cl < it)) { if (d > 0) d--; p = cl + 7; continue; }
        const char *cls = it + 13;
        const char *pe = strstr(it, "</Properties>");
        if (!pe) break;
        int idx = -1;
        int isPart = !strncmp(cls, "Part\"", 5) || !strncmp(cls, "SpawnLocation\"", 14) ||
                     !strncmp(cls, "WedgePart\"", 10) || !strncmp(cls, "MeshPart\"", 9) ||
                     !strncmp(cls, "TrussPart\"", 10) || !strncmp(cls, "CornerWedgePart\"", 16);
        int isScript = !strncmp(cls, "Script\"", 7) || !strncmp(cls, "LocalScript\"", 12);
        if (isPart && nparts < MAXP) {
            const char *s = findIn(it, pe, "name=\"size\"");
            if (!s) s = findIn(it, pe, "name=\"Size\"");
            const char *c = findIn(it, pe, "name=\"CFrame\"");
            if (s && c) {
                float sx = tagF(s, pe, "<X>"), sy = tagF(s, pe, "<Y>"), sz = tagF(s, pe, "<Z>");
                float x = tagF(c, pe, "<X>"), y = tagF(c, pe, "<Y>"), z = tagF(c, pe, "<Z>");
                float r00 = tagF(c, pe, "<R00>"), r01 = tagF(c, pe, "<R01>"), r02 = tagF(c, pe, "<R02>");
                if (fabsf(r00) < 0.5f && fabsf(r02) > 0.5f) { float t = sx; sx = sz; sz = t; }
                else if (fabsf(r00) < 0.5f && fabsf(r01) > 0.5f) { float t = sx; sx = sy; sy = t; }
                u16 col = RGB15(18, 18, 18);
                const char *k = valOf(it, pe, "name=\"Color3uint8\"");
                if (k) {
                    unsigned long v = strtoul(k, NULL, 10);
                    col = RGB15((v >> 19) & 31, (v >> 11) & 31, (v >> 3) & 31);
                } else {
                    const char *c3 = findIn(it, pe, "<Color3 name=\"Color\"");
                    if (c3) {
                        float r = tagF(c3, pe, "<R>"), g = tagF(c3, pe, "<G>"), b = tagF(c3, pe, "<B>");
                        col = RGB15((int)(r * 31), (int)(g * 31), (int)(b * 31));
                    }
                }
                int n = addPart(x, y, z, sx, sy, sz, col);
                if (n >= 0) {
                    Part *q = &parts[n];
                    const char *nm = valOf(it, pe, "name=\"Name\"");
                    if (nm) { int i = 0; while (nm[i] && nm[i] != '<' && i < 23) { q->name[i] = nm[i]; i++; } q->name[i] = 0; }
                    const char *cc = valOf(it, pe, "name=\"CanCollide\"");
                    if (cc && !strncmp(cc, "false", 5)) q->solid = 0;
                    const char *tr = valOf(it, pe, "name=\"Transparency\"");
                    if (tr) { q->trans = (float)atof(tr); if (q->trans > 0.95f) q->vis = 0; }
                    if (sx < 0.2f && sy < 0.2f && sz < 0.2f) q->vis = 0;
                    if (!strncmp(cls, "SpawnLocation\"", 14)) {
                        spawnX = x * S; spawnY = (y + sy * 0.5f + 3) * S; spawnZ = z * S;
                    }
                    idx = n;
                }
            }
        } else if (isScript && nscripts < MAXS) {
            const char *so = findIn(it, pe, "name=\"Source\"");
            const char *cd = so ? strstr(so, "<![CDATA[") : NULL;
            const char *ce = cd ? strstr(cd + 9, "]]>") : NULL;
            if (cd && ce) {
                int len = (int)(ce - (cd + 9));
                if (len > MAXSRC) len = MAXSRC;
                char *s = (char *)malloc(len + 1);
                if (s) {
                    memcpy(s, cd + 9, len); s[len] = 0;
                    scripts[nscripts].src = s;
                    scripts[nscripts].part = (d > 0 && d - 1 < 64) ? stack[d - 1] : -1;
                    nscripts++;
                }
            }
        }
        if (d < 64) stack[d] = idx;
        d++;
        p = pe + 13;
    }
}

static void loadPlace(const char *name) {
    char path[128];
    snprintf(path, sizeof path, "/Roroblox/%s", name);
    strncpy(placeName, name, 63); placeName[63] = 0;
    freeScripts();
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
        addLog("Binary .rbxl: not yet,");
        addLog("save as .rbxlx in Studio.");
        defaultWorld();
    } else {
        parseXml(buf);
        char m[32]; snprintf(m, 32, "%d parts %d scripts", nparts, nscripts); addLog(m);
        if (nparts == 0) { addLog("No parts found"); defaultWorld(); }
    }
    free(buf);
}

// ------------------------------------------------------------------ Lua ----
static lua_State *L;
static const char PRELUDE[] =
"local cache, sigs, handlers, sched, diedH = {}, {}, {}, {}, {}\n"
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
"function table.find(t, v) for i, x in ipairs(t) do if x == v then return i end end end\n"
"Vector3 = {}\n"
"Vector3.__index = function(t, k)\n"
"  if k == \"Magnitude\" then return math.sqrt(t.X * t.X + t.Y * t.Y + t.Z * t.Z) end\n"
"  return Vector3[k]\n"
"end\n"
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
"local function sig(i)\n"
"  local s = sigs[i]\n"
"  if s then return s end\n"
"  s = {}\n"
"  handlers[i] = {}\n"
"  s.Connect = function(self, fn)\n"
"    table.insert(handlers[i], fn)\n"
"    __listen(i)\n"
"    return {Disconnect = function() end}\n"
"  end\n"
"  s.connect = s.Connect\n"
"  s.Wait = function() wait(0.1) end\n"
"  sigs[i] = s\n"
"  return s\n"
"end\n"
"function __fire(i)\n"
"  local hs = handlers[i]\n"
"  if hs then for _, fn in ipairs(hs) do spawn(fn, __root) end end\n"
"end\n"
"local VEC = {Position = true, Size = true}\n"
"local METH = {\n"
"  Destroy = function(self) __set(self.__i, \"Destroy\") end,\n"
"  IsA = function(self, c) return c == \"BasePart\" or c == \"Part\" or c == \"Instance\" end,\n"
"  FindFirstChild = function() return nil end,\n"
"  GetChildren = function() return {} end,\n"
"}\n"
"local PartMT = {}\n"
"function PartMT.__index(t, k)\n"
"  local i = rawget(t, \"__i\")\n"
"  if k == \"Touched\" then return sig(i) end\n"
"  if k == \"Parent\" then return workspace end\n"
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
"  else __set(i, k, v) end\n"
"end\n"
"local function part(i)\n"
"  local p = cache[i]\n"
"  if not p then p = setmetatable({__i = i}, PartMT); cache[i] = p end\n"
"  return p\n"
"end\n"
"workspace = setmetatable({Name = \"Workspace\"}, {__index = function(t, k)\n"
"  if k == \"FindFirstChild\" or k == \"WaitForChild\" then\n"
"    return function(self, n) local i = __find(n); if i then return part(i) end end\n"
"  end\n"
"  if k == \"GetChildren\" then\n"
"    return function() local r = {}; for i = 1, __count() do r[#r + 1] = part(i) end; return r end\n"
"  end\n"
"  local i = __find(k)\n"
"  if i then return part(i) end\n"
"end})\n"
"local hum = setmetatable({Name = \"Humanoid\", ClassName = \"Humanoid\", Died = {\n"
"  Connect = function(self, fn) diedH[#diedH + 1] = fn; return {Disconnect = function() end} end}}, {\n"
"  __index = function(t, k) return __getp(k) end,\n"
"  __newindex = function(t, k, v) __setp(k, v) end})\n"
"local char = {Name = \"Character\", Humanoid = hum, Parent = workspace}\n"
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
"local player = {Name = \"Player\", UserId = 1, Character = char}\n"
"local Players = {LocalPlayer = player, GetPlayerFromCharacter = function() return player end,\n"
"  GetPlayers = function() return {player} end}\n"
"game = setmetatable({Workspace = workspace, Players = Players,\n"
"  GetService = function(self, n)\n"
"    if n == \"Workspace\" then return workspace elseif n == \"Players\" then return Players end\n"
"    return dummy\n"
"  end}, {__index = function() return dummy end})\n"
"Instance = {new = function(cn)\n"
"  if cn == \"Part\" or cn == \"SpawnLocation\" then\n"
"    local i = __new()\n"
"    if i then return part(i) end\n"
"  end\n"
"  return dummy\n"
"end}\n"
"function __run(src, pi)\n"
"  local env = setmetatable({script = {Name = \"Script\", Parent = pi and part(pi) or workspace}}, {__index = _G})\n"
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
    if (!strcmp(k, "Size")) { lua_pushnumber(l, p->hx * 2 / S); lua_pushnumber(l, p->hy * 2 / S); lua_pushnumber(l, p->hz * 2 / S); return 3; }
    if (!strcmp(k, "Color")) {
        lua_pushnumber(l, (p->col & 31) / 31.0f); lua_pushnumber(l, ((p->col >> 5) & 31) / 31.0f);
        lua_pushnumber(l, ((p->col >> 10) & 31) / 31.0f); return 3;
    }
    if (!strcmp(k, "Name")) { lua_pushstring(l, p->name); return 1; }
    if (!strcmp(k, "Transparency")) { lua_pushnumber(l, p->trans); return 1; }
    if (!strcmp(k, "CanCollide")) { lua_pushboolean(l, p->solid); return 1; }
    if (!strcmp(k, "Anchored")) { lua_pushboolean(l, 1); return 1; }
    lua_pushnil(l); return 1;
}
static int c5(float v) { int i = (int)(v * 31.0f + 0.5f); return i < 0 ? 0 : (i > 31 ? 31 : i); }
static int l_set(lua_State *l) {
    Part *p = &parts[pidx(l, 1)];
    const char *k = luaL_checkstring(l, 2);
    if (!strcmp(k, "Position")) { p->x = luaL_checknumber(l, 3) * S; p->y = luaL_checknumber(l, 4) * S; p->z = luaL_checknumber(l, 5) * S; }
    else if (!strcmp(k, "Size")) { p->hx = luaL_checknumber(l, 3) * S * 0.5f; p->hy = luaL_checknumber(l, 4) * S * 0.5f; p->hz = luaL_checknumber(l, 5) * S * 0.5f; }
    else if (!strcmp(k, "Color")) p->col = RGB15(c5(luaL_checknumber(l, 3)), c5(luaL_checknumber(l, 4)), c5(luaL_checknumber(l, 5)));
    else if (!strcmp(k, "Transparency")) { p->trans = luaL_checknumber(l, 3); p->vis = p->trans < 0.95f; }
    else if (!strcmp(k, "CanCollide")) p->solid = lua_toboolean(l, 3);
    else if (!strcmp(k, "Name")) { strncpy(p->name, luaL_checkstring(l, 3), 23); p->name[23] = 0; }
    else if (!strcmp(k, "Destroy")) { p->hx = p->hy = p->hz = 0; p->solid = p->vis = p->listen = 0; }
    return 0;
}
static int l_listen(lua_State *l) { parts[pidx(l, 1)].listen = 1; return 0; }
static int l_new(lua_State *l) {
    int n = addPart(0, 3, 0, 4, 1, 2, RGB15(18, 18, 18));
    if (n < 0) lua_pushnil(l); else lua_pushinteger(l, n + 1);
    return 1;
}
static int l_getp(lua_State *l) {
    const char *k = luaL_checkstring(l, 1);
    if (!strcmp(k, "Position")) { lua_pushnumber(l, px / S); lua_pushnumber(l, py / S); lua_pushnumber(l, pz / S); return 3; }
    if (!strcmp(k, "Health")) { lua_pushnumber(l, plHealth); return 1; }
    if (!strcmp(k, "MaxHealth")) { lua_pushnumber(l, 100); return 1; }
    if (!strcmp(k, "WalkSpeed")) { lua_pushnumber(l, plWalk); return 1; }
    if (!strcmp(k, "JumpPower")) { lua_pushnumber(l, plJump); return 1; }
    lua_pushnil(l); return 1;
}
static int l_setp(lua_State *l) {
    const char *k = luaL_checkstring(l, 1);
    if (!strcmp(k, "Position")) { px = luaL_checknumber(l, 2) * S; py = luaL_checknumber(l, 3) * S; pz = luaL_checknumber(l, 4) * S; vy = 0; }
    else if (!strcmp(k, "Health")) { plHealth = luaL_checknumber(l, 2); if (plHealth <= 0) needRespawn = 1; }
    else if (!strcmp(k, "WalkSpeed")) plWalk = luaL_checknumber(l, 2);
    else if (!strcmp(k, "JumpPower")) plJump = luaL_checknumber(l, 2);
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
    lua_register(L, "__log", l_log);   lua_register(L, "__count", l_count);
    lua_register(L, "__find", l_find); lua_register(L, "__get", l_get);
    lua_register(L, "__set", l_set);   lua_register(L, "__listen", l_listen);
    lua_register(L, "__new", l_new);   lua_register(L, "__getp", l_getp);
    lua_register(L, "__setp", l_setp);
    if (luaL_dostring(L, PRELUDE)) { luaErr(); luaStop(); return; }
    for (int i = 0; i < nscripts; i++) {
        lua_getglobal(L, "__run");
        lua_pushstring(L, scripts[i].src);
        if (scripts[i].part >= 0) lua_pushinteger(L, scripts[i].part + 1); else lua_pushnil(L);
        if (lua_pcall(L, 2, 0, 0)) luaErr();
    }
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

// ------------------------------------------------------------- drawing ----
static u16 shade(u16 c, int f) {
    int r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    return RGB15((r * f) >> 4, (g * f) >> 4, (b * f) >> 4);
}

static void box(float x0, float y0, float z0, float x1, float y1, float z1, u16 c) {
    glBegin(GL_QUADS);
    glColor(shade(c, 16));
    glVertex3f(x0, y1, z0); glVertex3f(x0, y1, z1); glVertex3f(x1, y1, z1); glVertex3f(x1, y1, z0);
    glColor(shade(c, 13));
    glVertex3f(x0, y0, z1); glVertex3f(x1, y0, z1); glVertex3f(x1, y1, z1); glVertex3f(x0, y1, z1);
    glColor(shade(c, 10));
    glVertex3f(x0, y0, z0); glVertex3f(x0, y1, z0); glVertex3f(x1, y1, z0); glVertex3f(x1, y0, z0);
    glColor(shade(c, 11));
    glVertex3f(x1, y0, z0); glVertex3f(x1, y1, z0); glVertex3f(x1, y1, z1); glVertex3f(x1, y0, z1);
    glColor(shade(c, 8));
    glVertex3f(x0, y0, z0); glVertex3f(x0, y0, z1); glVertex3f(x0, y1, z1); glVertex3f(x0, y1, z0);
    glEnd();
}

static void quad(float x0, float y0, float x1, float y1, float z, u16 c) {
    glBegin(GL_QUADS);
    glColor(c);
    glVertex3f(x0, y1, z); glVertex3f(x1, y1, z); glVertex3f(x1, y0, z); glVertex3f(x0, y0, z);
    glEnd();
}

static void drawIcon(float x, float y, float s, float rot, float z) {
    glPushMatrix();
    glTranslatef(x, y, z);
    glRotatef(rot, 0, 1, 0);
    glBindTexture(0, texId);
    glBegin(GL_QUADS);
    glColor(RGB15(31, 31, 31));
    glTexCoord2f(0, 0);   glVertex3f(-s, s, 0);
    glTexCoord2f(32, 0);  glVertex3f(s, s, 0);
    glTexCoord2f(32, 32); glVertex3f(s, -s, 0);
    glTexCoord2f(0, 32);  glVertex3f(-s, -s, 0);
    glEnd();
    glBindTexture(0, 0);
    glPopMatrix(1);
}

// pixel font for the letters in ROROBLOX
static const char *GLY[5][7] = {
    {"1111.", "1...1", "1...1", "1111.", "1.1..", "1..1.", "1...1"},   // R
    {".111.", "1...1", "1...1", "1...1", "1...1", "1...1", ".111."},   // O
    {"1111.", "1...1", "1...1", "1111.", "1...1", "1...1", "1111."},   // B
    {"1....", "1....", "1....", "1....", "1....", "1....", "11111"},   // L
    {"1...1", "1...1", ".1.1.", "..1..", ".1.1.", "1...1", "1...1"},   // X
};
static void drawTitle(float cx, float cy, float p, u16 col, float z) {
    const char *s = "ROROBLOX";
    int n = 8;
    float x0 = cx - (n * 6 - 1) * p * 0.5f;
    for (int i = 0; i < n; i++) {
        int g = s[i] == 'R' ? 0 : s[i] == 'O' ? 1 : s[i] == 'B' ? 2 : s[i] == 'L' ? 3 : 4;
        for (int r = 0; r < 7; r++)
            for (int c = 0; c < 5; c++)
                if (GLY[g][r][c] == '1') {
                    float x = x0 + (i * 6 + c) * p, y = cy - r * p;
                    quad(x, y - p, x + p, y, z, col);
                }
    }
}

static void drawWorld(float cx, float cy, float cz) {
    int drawn = 0;
    for (int i = 0; i < nparts && drawn < MAXDRAW; i++) {
        Part *p = &parts[i];
        if (!p->vis) continue;
        if (fabsf(p->x - cx) > p->hx + WIN || fabsf(p->z - cz) > p->hz + WIN) continue;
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
    box(-0.25f, 0.5f, -0.125f, 0.25f, 1.0f, 0.125f, RGB15(5, 12, 31));
    box(-0.15f, 1.0f, -0.15f, 0.15f, 1.3f, 0.15f, RGB15(31, 27, 6));
    box(-0.09f, 1.08f, 0.15f, 0.09f, 1.18f, 0.165f, RGB15(2, 2, 2));
    for (int s = -1; s <= 1; s += 2) {
        glPushMatrix();
        glTranslatef(0.125f * s, 0.5f, 0);
        glRotatef(swing * s, 1, 0, 0);
        box(-0.125f, -0.5f, -0.125f, 0.125f, 0, 0.125f, RGB15(6, 22, 8));
        glPopMatrix(1);
        glPushMatrix();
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

static void refreshNear(void) {
    nnear = 0;
    for (int i = 0; i < nparts && nnear < 160; i++) {
        Part *p = &parts[i];
        if (!p->solid) continue;
        if (fabsf(p->x - px) > p->hx + 1.5f || fabsf(p->z - pz) > p->hz + 1.5f ||
            fabsf(p->y - py) > p->hy + 3.0f) continue;
        nearIdx[nnear++] = i;
    }
}
static int hits(float x, float y, float z) {
    for (int k = 0; k < nnear; k++) {
        Part *p = &parts[nearIdx[k]];
        if (x + PW > p->x - p->hx && x - PW < p->x + p->hx &&
            y + PH > p->y - p->hy && y < p->y + p->hy &&
            z + PW > p->z - p->hz && z - PW < p->z + p->hz) return 1;
    }
    return 0;
}
static void doRespawn(void) {
    px = spawnX; py = spawnY; pz = spawnZ; vy = 0; plHealth = 100; needRespawn = 0;
    luaFire("__died", 0);
}
static void checkTouches(void) {
    if (!L) return;
    for (int i = 0; i < nparts; i++) {
        Part *p = &parts[i];
        if (!p->listen) continue;
        int t = (px + PW + 0.06f > p->x - p->hx && px - PW - 0.06f < p->x + p->hx &&
                 py + PH + 0.06f > p->y - p->hy && py - 0.06f < p->y + p->hy &&
                 pz + PW + 0.06f > p->z - p->hz && pz - PW - 0.06f < p->z + p->hz);
        if (t && !p->touching) luaFire("__fire", i + 1);
        p->touching = t;
    }
}

// ------------------------------------------------------------------ UI ----
static void drawBottomHud(void) {
    iprintf("\x1b[0;0H");
    iprintf("%-31.31s\n", placeName);
    iprintf("hp%-3d x%-4d y%-4d z%-4d     \n", (int)plHealth, (int)(px / S), (int)(py / S), (int)(pz / S));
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
    glBindTexture(0, 0);
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE);
}

static u16 hashColor(const char *s) {
    unsigned h = 5381;
    while (*s) h = h * 33 + (unsigned char)*s++;
    return RGB15(7 + (h & 15), 7 + ((h >> 4) & 15), 7 + ((h >> 8) & 15));
}
static const char *entryName(int i) { return i == 0 ? "Demo World" : files[i - 1]; }

static void drawMenuList(int sel, int n) {
    consoleClear();
    iprintf("\x1b[36m  ROROBLOX  -  Games\x1b[37m\n");
    iprintf("\x1b[32m  tap a game, tap again to play\x1b[37m\n\n");
    int first = sel > 16 ? sel - 16 : 0;
    for (int i = 0; i < 17; i++) {
        int e = first + i;
        if (e < n) iprintf(e == sel ? "\x1b[33m> %-28.28s\x1b[37m\n" : "  %-28.28s\n", entryName(e));
        else iprintf("\n");
    }
    iprintf("\x1b[36mA/tap play   SELECT rescan\x1b[37m\n");
    iprintf("\x1b[32m/Roroblox/*.rbxlx on SD\x1b[37m");
}

int main(void) {
    videoSetMode(MODE_0_3D);
    lcdMainOnTop();
    glInit();
    glEnable(GL_TEXTURE_2D);
    glClearColor(3, 5, 14, 31);
    glClearPolyID(63);
    glClearDepth(0x7FFF);
    initTexture();
    consoleDemoInit();
    setBrightness(3, 16);   // start fully white

    int fatOk = fatInitDefault();
    if (fatOk) scanFiles();

    int state = 0, sel = 0, frame = 0, mframe = 0, menuDirty = 1;
    float yaw = 0, pitch = 0.5f, facing = 0, walk = 0, scroll = 0, spin = 0;
    int onGround = 0, lastTx = 0, lastTy = 0, blink = -1;
    touchPosition t;

    while (1) {
        scanKeys();
        int down = keysDown(), held = keysHeld();
        touchRead(&t);

        if (state == 0) {                                  // ---------- splash
            int fade = 16 - (frame * 16) / 60;
            setBrightness(3, fade > 0 ? fade : 0);
            spin += 0.03f;
            render3dBase();
            gluLookAt(0, 0, 6, 0, 0, 0, 0, 1, 0);
            for (int i = 0; i < 5; i++) {                  // floating blocks
                float a = spin + i * 1.2566f;
                glPushMatrix();
                glTranslatef(cosf(a) * 3.6f, sinf(a * 1.3f) * 2.2f, -2.0f);
                glRotatef(a * 57.3f, 1, 1, 0);
                box(-0.35f, -0.35f, -0.35f, 0.35f, 0.35f, 0.35f, hashColor(i == 0 ? "a" : i == 1 ? "bb" : i == 2 ? "ccc" : i == 3 ? "dddd" : "eeeee"));
                glPopMatrix(1);
            }
            drawIcon(0, 1.0f, 1.5f, sinf(spin * 2) * 25, 0);
            drawTitle(0.06f, -1.34f, 0.19f, RGB15(2, 2, 6), -0.05f);   // shadow
            drawTitle(0, -1.28f, 0.19f, RGB15(31, 31, 31), 0);
            if (frame > 60) {
                int b = (frame / 30) & 1;
                if (b != blink) {
                    blink = b;
                    consoleClear();
                    if (b) iprintf("\n\n\n\n\n\n\n\n\n\n\n\x1b[33m  Press the screen or A\n          to start\x1b[37m");
                    else iprintf("\n\n\n\n\n\n\n\n\n\n\n\n\n\n  Roroblox for DSi");
                }
                if ((down & KEY_A) || (down & KEY_TOUCH)) { state = 1; menuDirty = 1; mframe = 0; consoleClear(); }
            }
        } else if (state == 1) {                           // ---------- menu
            int n = nfiles + 1;
            if (down & KEY_UP)   { sel = (sel + n - 1) % n; menuDirty = 1; }
            if (down & KEY_DOWN) { sel = (sel + 1) % n; menuDirty = 1; }
            if (down & KEY_SELECT && fatOk) { scanFiles(); n = nfiles + 1; if (sel >= n) sel = 0; menuDirty = 1; }
            int play = down & KEY_A;
            if (down & KEY_TOUCH) {
                int row = t.py / 8 - 3, first = sel > 16 ? sel - 16 : 0;
                if (row >= 0 && row < 17 && first + row < n) {
                    int e = first + row;
                    if (e == sel) play = 1; else { sel = e; menuDirty = 1; }
                }
            }
            if (play) {
                consoleClear();
                iprintf("\n\n\n\n\n\n\n\n\n\n\n\x1b[33m        Loading...\x1b[37m");
                nparts = 0; nlog = 0;
                if (sel == 0) { strcpy(placeName, "Demo World"); freeScripts(); defaultWorld(); addLog("Demo world loaded"); }
                else loadPlace(files[sel - 1]);
                luaStart();
                px = spawnX; py = spawnY; pz = spawnZ; vy = 0; yaw = 0; pitch = 0.5f;
                plHealth = 100; plWalk = 16; plJump = 50; needRespawn = 0;
                consoleClear();
                state = 2; frame = 0;
                continue;
            }
            if (menuDirty) { drawMenuList(sel, n); menuDirty = 0; }

            // top screen: Roblox-style carousel of games
            mframe++;
            scroll += (sel - scroll) * 0.2f;
            render3dBase();
            gluLookAt(0, 0, 6, 0, 0, 0, 0, 1, 0);
            drawTitle(0.04f, 3.34f, 0.13f, RGB15(2, 2, 6), -0.05f);
            drawTitle(0, 3.4f, 0.13f, RGB15(31, 31, 31), 0);
            for (int i = 0; i < n; i++) {
                float dd = i - scroll, ad = fabsf(dd);
                if (ad > 2.6f) continue;
                int isel = (i == sel);
                glPushMatrix();
                glTranslatef(dd * 2.5f, -0.2f, -ad * 0.7f);
                glRotatef(-dd * 22.0f, 0, 1, 0);
                float s = isel ? 1.12f : 0.9f;
                quad(-1.0f * s - 0.07f, -1.2f * s - 0.07f, 1.0f * s + 0.07f, 1.2f * s + 0.07f, -0.03f,
                     isel ? RGB15(31, 28, 6) : RGB15(6, 8, 14));
                quad(-1.0f * s, -1.2f * s, 1.0f * s, 1.2f * s, 0, i == 0 ? RGB15(10, 18, 31) : hashColor(entryName(i)));
                quad(-1.0f * s, -1.2f * s, 1.0f * s, -0.7f * s, 0.01f, RGB15(3, 4, 9));
                drawIcon(0, 0.25f * s, 0.62f * s, isel ? sinf(mframe * 0.06f) * 20 : 0, 0.03f);
                glPopMatrix(1);
            }
        } else {                                           // ---------- game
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

            float fwd = 0, str = 0;
            if (held & KEY_UP)    fwd += 1;
            if (held & KEY_DOWN)  fwd -= 1;
            if (held & KEY_RIGHT) str += 1;
            if (held & KEY_LEFT)  str -= 1;
            float sy = sinf(yaw), cy = cosf(yaw);
            float mx = -sy * fwd + cy * str, mz = -cy * fwd - sy * str;
            float ml = sqrtf(mx * mx + mz * mz);
            if (ml > 0) { mx /= ml; mz /= ml; facing = atan2f(mx, mz) * 57.2958f; walk += 0.35f; }
            else walk = 0;
            float spd = SPD * (plWalk / 16.0f);
            float dx = mx * spd, dz = mz * spd;

            refreshNear();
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
            if ((held & KEY_A) && onGround) { vy = JUMP * (plJump / 50.0f); onGround = 0; }
            vy -= GRAV; if (vy < -0.5f) vy = -0.5f;
            float ny = py + vy;
            if (!hits(px, ny, pz)) { py = ny; onGround = 0; }
            else { if (vy < 0) onGround = 1; vy = 0; }

            checkTouches();
            luaTick();
            if (py < -40 || (down & KEY_SELECT)) needRespawn = 1;
            if (needRespawn) doRespawn();
            if (down & KEY_START) {
                luaStop(); freeScripts();
                state = 1; menuDirty = 1; consoleClear(); continue;
            }

            float dist = 2.2f;
            float cx = px + sy * cosf(pitch) * dist;
            float cyy = py + 0.8f + sinf(pitch) * dist;
            float cz = pz + cy * cosf(pitch) * dist;
            render3dBase();
            gluLookAt(cx, cyy, cz, px, py + 0.7f, pz, 0, 1, 0);
            drawWorld(px, py, pz);
            drawCharacter(px, py, pz, facing, onGround ? sinf(walk) * 45 : 40);
            if ((frame % 8) == 0) drawBottomHud();
        }

        glFlush(0);
        swiWaitForVBlank();
        frame++;
    }
    return 0;
}
