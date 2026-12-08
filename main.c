// Nullscape 3DS - 3D platformer edition (citro3d).
// Collect gifts -> touch the Beacon -> Rush: platforms crumble, grab Golden Gifts, reach the Exit.
// Controls: Circle Pad/D-pad move, B jump, A dash, L/R camera, Start quit. 3D slider = stereoscopic 3D.

#include <3ds.h>
#include <citro3d.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>

extern const u8 vshader_shbin[];
extern const u32 vshader_shbin_size;

#define DISPLAY_TRANSFER_FLAGS \
  (GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | \
   GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | \
   GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))

#define PI 3.14159265f
#define TH 1.0f            // platform thickness
#define PR 0.30f           // player radius
#define PH 0.90f           // player height
#define MAXP 64
#define MAXG 40
#define MAXM 24
#define MAXPAD 6
#define MAXE 24
#define MAXPART 64
#define MAXSTAR 90
#define MAXDECO 14
#define PLATV 150          // vertices per platform (body + 4 studs)
#define CUBE_OFF 0
#define OCT_OFF 36
#define STAR_OFF 60
#define PLAT_OFF (STAR_OFF + MAXSTAR * 36)
#define VBO_VERTS (PLAT_OFF + MAXP * PLATV)
#define RND(n) (rand() % (n))

enum { S_TITLE, S_PLAY, S_VOTE, S_SHOP, S_OVER };
enum { P_COLLECT, P_RUSH };

typedef struct { float x, y, z, r, g, b, a; } Vtx;
typedef struct { float x, y, z, hw, hd, dropY, dropV, shake, fallAt; int state, vstart, kind; } Plat; // state 0 solid,1 shaking,2 falling,3 gone
typedef struct { int plat; float dx, dz; int got, gold; } Gift;
typedef struct { int plat; float dx, dz; int alive; } Spot;
typedef struct { int type, plat; float x, y, z, dx, dz, t, w; } Enemy;     // type 0 chaser, 1 springer, 2 orb
typedef struct { float x, y, z, vx, vy, vz, life, r, g, b, sz; } Part;
typedef struct { float x, y, z, s, h; } Deco;

// ---------- GPU / mesh ----------
static Vtx *vbo; static int vc;
static C3D_Mtx gvp;
static int uProj, uTint;
static DVLB_s *vsh_dvlb; static shaderProgram_s program;

// ---------- world ----------
static Plat plats[MAXP]; static int np, nMain, exitP, beaconP;
static Gift gifts[MAXG]; static int ng;
static Spot mines[MAXM]; static int nm;
static Spot pads[MAXPAD]; static int nPads;
static Enemy en[MAXE]; static int ne;
static Part parts[MAXPART]; static int partHead;
static Deco deco[MAXDECO];
static float deathY;
static int needBake = 1;

// ---------- player ----------
static float px, py, pz, vx, vy, vz, pyaw, fdx = 0, fdz = -1;
static int grounded, gp;
static float coyote, jumpBuf, dashT, dashCd, stun;
static int airLeft, shield, cls;

// ---------- run state ----------
static int level, state, phase, goldGot, wallet, beaconOn, dirty = 1;
static float rushT, animT, cyaw, camX, camY, camZ;
static int extraChasers, springers, orbs, airMax;
static float enemySpd = 1.0f, spdMul = 1.0f, collapseMul = 1.0f, dashCdBase = 0;
static int vopt[3], vsel, shopSel;

static const char *clsName[2] = { "Diver", "Charger" };
static const char *voteName[6] = {
  "Enemy: Chaser (+1)", "Enemy: Springer (+1)", "Enemy: Homing Orb (+1)",
  "Curse: Enemies faster", "Curse: You are slower", "Curse: Faster collapse"
};

static float frand(void) { return (rand() & 0x7fff) / 32768.0f; }

static void hsv(float h, float s, float v, float *o) {
  h = h - floorf(h);
  int i = (int)(h * 6.0f); float f = h * 6.0f - i;
  float p = v * (1 - s), q = v * (1 - f * s), t = v * (1 - (1 - f) * s), r, g, b;
  switch (i % 6) {
    case 0: r = v; g = t; b = p; break;
    case 1: r = q; g = v; b = p; break;
    case 2: r = p; g = v; b = t; break;
    case 3: r = p; g = q; b = v; break;
    case 4: r = t; g = p; b = v; break;
    default: r = v; g = p; b = q; break;
  }
  o[0] = r; o[1] = g; o[2] = b;
}

// ---------- mesh emit ----------
static void vtx(float x, float y, float z, float r, float g, float b) {
  Vtx *v = &vbo[vc++];
  v->x = x; v->y = y; v->z = z; v->r = r; v->g = g; v->b = b; v->a = 1.0f;
}
static void quad4(const float p[4][3], float r, float g, float b) {
  static const int idx[6] = { 0, 1, 2, 0, 2, 3 };
  for (int i = 0; i < 6; i++) vtx(p[idx[i]][0], p[idx[i]][1], p[idx[i]][2], r, g, b);
}
static void emitBox(float cx, float cy, float cz, float hx, float hy, float hz,
                    const float *top, const float *side, int bottom) {
  float x0 = cx - hx, x1 = cx + hx, y0 = cy - hy, y1 = cy + hy, z0 = cz - hz, z1 = cz + hz;
  float tp[4][3] = { {x0,y1,z0}, {x1,y1,z0}, {x1,y1,z1}, {x0,y1,z1} };
  float fr[4][3] = { {x0,y0,z1}, {x1,y0,z1}, {x1,y1,z1}, {x0,y1,z1} };
  float bk[4][3] = { {x1,y0,z0}, {x0,y0,z0}, {x0,y1,z0}, {x1,y1,z0} };
  float rt[4][3] = { {x1,y0,z1}, {x1,y0,z0}, {x1,y1,z0}, {x1,y1,z1} };
  float lf[4][3] = { {x0,y0,z0}, {x0,y0,z1}, {x0,y1,z1}, {x0,y1,z0} };
  float bt[4][3] = { {x0,y0,z0}, {x1,y0,z0}, {x1,y0,z1}, {x0,y0,z1} };
  quad4(tp, top[0], top[1], top[2]);
  quad4(fr, side[0] * 0.85f, side[1] * 0.85f, side[2] * 0.85f);
  quad4(bk, side[0] * 0.60f, side[1] * 0.60f, side[2] * 0.60f);
  quad4(rt, side[0] * 0.75f, side[1] * 0.75f, side[2] * 0.75f);
  quad4(lf, side[0] * 0.65f, side[1] * 0.65f, side[2] * 0.65f);
  if (bottom) quad4(bt, side[0] * 0.45f, side[1] * 0.45f, side[2] * 0.45f);
}
static void emitOcta(void) {
  static const float P[6][3] = { {.5f,0,0}, {-.5f,0,0}, {0,.5f,0}, {0,-.5f,0}, {0,0,.5f}, {0,0,-.5f} };
  static const int F[8][3] = { {2,0,4}, {2,4,1}, {2,1,5}, {2,5,0}, {3,4,0}, {3,1,4}, {3,5,1}, {3,0,5} };
  static const float sh[8] = { 1.0f, 0.85f, 0.75f, 0.92f, 0.55f, 0.50f, 0.45f, 0.60f };
  for (int f = 0; f < 8; f++)
    for (int k = 0; k < 3; k++)
      vtx(P[F[f][k]][0], P[F[f][k]][1], P[F[f][k]][2], sh[f], sh[f], sh[f]);
}

static float extentAlong(float h, float hw, float hd) {
  float c = fabsf(cosf(h)) / hw, s = fabsf(sinf(h)) / hd;
  return 1.0f / fmaxf(c, s);
}
static int overlaps(float x, float y, float z, float hw, float hd, int skip) {
  for (int j = 0; j < np; j++) {
    if (j == skip) continue;
    Plat *q = &plats[j];
    if (fabsf(x - q->x) < hw + q->hw + 0.7f && fabsf(z - q->z) < hd + q->hd + 0.7f && fabsf(y - q->y) < 3.2f) return 1;
  }
  return 0;
}
static void setPlat(int i, float x, float y, float z, float hw, float hd, int kind) {
  Plat *p = &plats[i]; memset(p, 0, sizeof *p);
  p->x = x; p->y = y; p->z = z; p->hw = hw; p->hd = hd; p->kind = kind; p->fallAt = -1.0f;
}
static float platTop(int i) { return plats[i].y + plats[i].dropY; }

static void bakePlat(int i) {
  Plat *p = &plats[i];
  vc = PLAT_OFF + i * PLATV; p->vstart = vc;
  float top[3], side[3], stud[3];
  float hue = i * 0.047f + level * 0.13f;
  if (p->kind == 2)      { top[0]=.85f; top[1]=.85f; top[2]=.95f; side[0]=.40f; side[1]=.40f; side[2]=.55f; hsv(hue, .6f, 1.0f, stud); }
  else if (p->kind == 3) { top[0]=1.0f; top[1]=.85f; top[2]=.35f; side[0]=.55f; side[1]=.40f; side[2]=.15f; stud[0]=1; stud[1]=1; stud[2]=.7f; }
  else if (p->kind == 4) { top[0]=.30f; top[1]=.95f; top[2]=.50f; side[0]=.12f; side[1]=.45f; side[2]=.25f; stud[0]=.6f; stud[1]=1; stud[2]=.7f; }
  else if (p->kind == 1) { hsv(hue, .35f, .85f, top); hsv(hue + .05f, .45f, .42f, side); hsv(hue + .5f, .6f, 1.0f, stud); }
  else                   { hsv(hue, .55f, .95f, top); hsv(hue + .05f, .6f, .50f, side); hsv(hue + .5f, .8f, 1.0f, stud); }
  emitBox(p->x, p->y - TH * 0.5f, p->z, p->hw, TH * 0.5f, p->hd, top, side, 0);
  for (int sx = -1; sx <= 1; sx += 2)
    for (int sz = -1; sz <= 1; sz += 2)
      emitBox(p->x + sx * (p->hw - 0.2f), p->y + 0.12f, p->z + sz * (p->hd - 0.2f), 0.12f, 0.12f, 0.12f, stud, stud, 0);
}

static int pickPlat(int avoidBeacon) {
  for (int t = 0; t < 60; t++) {
    int i = RND(np);
    if (i == 0 || i == exitP) continue;
    if (avoidBeacon && i == beaconP) continue;
    return i;
  }
  return 1;
}
static void offsetOn(int i, float *dx, float *dz) {
  *dx = (frand() * 2 - 1) * (plats[i].hw - 0.5f);
  *dz = (frand() * 2 - 1) * (plats[i].hd - 0.5f);
}

static void spawnParts(float x, float y, float z, int n, float r, float g, float b, float spd) {
  for (int i = 0; i < n; i++) {
    Part *p = &parts[partHead]; partHead = (partHead + 1) % MAXPART;
    float a = frand() * 2 * PI, e = frand() * spd;
    p->x = x; p->y = y; p->z = z; p->vx = cosf(a) * e; p->vz = sinf(a) * e; p->vy = frand() * spd + 1.5f;
    p->life = 0.6f + frand() * 0.4f; p->r = r; p->g = g; p->b = b; p->sz = 0.16f;
  }
}

// ---------- level generation ----------
static void newLevel(void) {
  np = 0;
  setPlat(0, 0, 0, 0, 2.2f, 2.2f, 2); np = 1;
  float h = frand() * 2 * PI, turn = 0;
  int n = 13 + level; if (n > 26) n = 26;
  for (int k = 1; k < n && np < MAXP - 12; k++) {
    Plat *pr = &plats[np - 1]; int placed = 0;
    for (int t = 0; t < 12 && !placed; t++) {
      float nt = t ? (frand() - 0.5f) * 3.2f : turn * 0.6f + (frand() - 0.5f) * 1.5f;
      float nh = h + nt;
      float hw = 1.0f + frand() * 1.3f, hd = 1.0f + frand() * 1.3f;
      float gap = 1.3f + frand() * (1.1f + fminf(level * 0.05f, 0.5f));
      float D = extentAlong(nh, pr->hw, pr->hd) + extentAlong(nh, hw, hd) + gap;
      float dy = frand() * 2.2f - 1.2f;
      if (pr->y > 18.0f) dy = -fabsf(dy);
      if (pr->y < -8.0f) dy = fabsf(dy);
      float nx = pr->x + cosf(nh) * D, nz = pr->z + sinf(nh) * D, ny = pr->y + dy;
      if (t == 11 || !overlaps(nx, ny, nz, hw, hd, np - 1)) {
        setPlat(np, nx, ny, nz, hw, hd, 0); np++; h = nh; turn = nt; placed = 1;
      }
    }
  }
  nMain = np;
  // side branches
  for (int k = 2; k < nMain - 1 && np < MAXP; k += 3) {
    Plat *a = &plats[k], *pr = &plats[k - 1];
    float h0 = atan2f(a->z - pr->z, a->x - pr->x) + ((rand() & 1) ? 1 : -1) * PI * 0.5f;
    for (int t = 0; t < 4; t++) {
      float hh = h0 + (t ? (frand() - 0.5f) * 1.2f : 0);
      float hw = 0.8f + frand() * 0.6f, hd = 0.8f + frand() * 0.6f;
      float D = extentAlong(hh, a->hw, a->hd) + extentAlong(hh, hw, hd) + 1.5f + frand() * 0.8f;
      float nx = a->x + cosf(hh) * D, nz = a->z + sinf(hh) * D, ny = a->y + (frand() * 2.0f - 1.0f);
      if (!overlaps(nx, ny, nz, hw, hd, -1)) { setPlat(np, nx, ny, nz, hw, hd, 1); np++; break; }
    }
  }
  exitP = nMain - 1; beaconP = nMain / 2; if (beaconP < 1) beaconP = 1;
  plats[exitP].kind = 4; plats[beaconP].kind = 3;
  float minY = 0; for (int i = 0; i < np; i++) if (plats[i].y < minY) minY = plats[i].y;
  deathY = minY - 14.0f;

  // gifts
  ng = 5 + level / 2; if (ng > 24) ng = 24;
  for (int i = 0; i < ng; i++) {
    gifts[i].plat = pickPlat(0); offsetOn(gifts[i].plat, &gifts[i].dx, &gifts[i].dz);
    gifts[i].got = 0; gifts[i].gold = 0;
  }
  // mines
  nm = 3 + level / 2; if (nm > MAXM) nm = MAXM;
  for (int i = 0; i < nm; i++) {
    mines[i].plat = pickPlat(1); offsetOn(mines[i].plat, &mines[i].dx, &mines[i].dz); mines[i].alive = 1;
  }
  // jump pads
  nPads = 2;
  for (int i = 0; i < nPads; i++) {
    pads[i].plat = 1 + RND(nMain - 2); if (pads[i].plat == beaconP) pads[i].plat = 1;
    pads[i].dx = (frand() * 2 - 1) * (plats[pads[i].plat].hw - 0.6f);
    pads[i].dz = (frand() * 2 - 1) * (plats[pads[i].plat].hd - 0.6f); pads[i].alive = 1;
  }
  // player
  px = plats[0].x; py = plats[0].y; pz = plats[0].z; vx = vy = vz = 0; pyaw = 0;
  grounded = 1; gp = 0; coyote = jumpBuf = dashT = dashCd = stun = 0; airLeft = airMax; shield = (cls == 1);
  phase = P_COLLECT; goldGot = 0; rushT = 0; beaconOn = 0;
  // enemies
  ne = 0;
  int total = 1 + extraChasers + springers + orbs; if (total > MAXE) total = MAXE;
  for (int i = 0; i < total; i++) {
    Enemy *e = &en[ne++]; memset(e, 0, sizeof *e);
    e->type = (i < 1 + extraChasers) ? 0 : (i < 1 + extraChasers + springers ? 1 : 2);
    if (e->type == 2) {
      float a = frand() * 2 * PI; e->x = px + cosf(a) * 12; e->z = pz + sinf(a) * 12; e->y = py + 5;
    } else {
      e->plat = pickPlat(0); float dx, dz; offsetOn(e->plat, &dx, &dz);
      e->x = plats[e->plat].x + dx; e->z = plats[e->plat].z + dz; e->y = plats[e->plat].y + 0.4f;
      e->w = 0; e->t = frand() * 6;
    }
  }
  memset(parts, 0, sizeof parts);
  for (int i = 0; i < MAXDECO; i++) {
    deco[i].x = (frand() - 0.5f) * 150; deco[i].z = (frand() - 0.5f) * 150;
    deco[i].y = -25 + frand() * 55; deco[i].s = 1.0f + frand() * 3.0f; deco[i].h = frand();
  }
  needBake = 1;   // meshes are rebuilt right after the GPU is idle (see main loop)
  camX = px; camY = py + 1; camZ = pz; cyaw = 0.6f;
  dirty = 1;
}

// ---------- flow ----------
static void startVote(void) {
  int n = 0;
  while (n < 3) {
    int v = RND(6), dup = 0;
    for (int i = 0; i < n; i++) if (vopt[i] == v) dup = 1;
    if (!dup) vopt[n++] = v;
  }
  vsel = 0; state = S_VOTE; dirty = 1;
}
static void applyVote(int v) {
  switch (v) {
    case 0: extraChasers++; break;
    case 1: springers++; break;
    case 2: orbs++; break;
    case 3: enemySpd += 0.15f; break;
    case 4: spdMul -= 0.07f; if (spdMul < 0.6f) spdMul = 0.6f; break;
    case 5: collapseMul *= 0.88f; break;
  }
}
static void nextStage(void) {
  if (level == 1 || level % 2 == 0) startVote();
  else { newLevel(); state = S_PLAY; }
  dirty = 1;
}
static void finishLevel(void) {
  wallet += goldGot;
  int L = level; level++;
  if (L == 3 || L == 5 || L == 8 || L % 10 == 0) { shopSel = 0; state = S_SHOP; dirty = 1; }
  else nextStage();
}
static void resetRun(void) {
  level = 1; wallet = 0; extraChasers = springers = orbs = 0; airMax = 0;
  enemySpd = 1.0f; spdMul = 1.0f; collapseMul = 1.0f; dashCdBase = 0;
  nextStage();
}
static void die(void) { state = S_OVER; dirty = 1; }

static void startRush(void) {
  phase = P_RUSH; beaconOn = 0; rushT = 0;
  float delay = fmaxf(0.7f, 1.5f - level * 0.03f) * collapseMul;
  for (int i = 0; i < np; i++) {
    Plat *p = &plats[i];
    if (i == exitP) p->fallAt = -1.0f;
    else if (i < beaconP) p->fallAt = 0.4f + i * 0.25f;
    else if (i < nMain) p->fallAt = (i - beaconP + 1) * delay + 1.0f;
    else p->fallAt = 2.0f + frand() * (nMain - beaconP) * delay * 0.8f;
  }
  int golds = 6;
  for (int i = ng; i < ng + golds && i < MAXG; i++) {
    int pl; do { pl = beaconP + RND(np - beaconP); } while (pl == exitP && np > beaconP + 1);
    gifts[i].plat = pl; offsetOn(pl, &gifts[i].dx, &gifts[i].dz); gifts[i].got = 0; gifts[i].gold = 1;
  }
  ng += golds; if (ng > MAXG) ng = MAXG;
  dirty = 1;
}

static void updateCollapse(float dt) {
  rushT += dt;
  for (int i = 0; i < np; i++) {
    Plat *p = &plats[i];
    if (p->state == 0 && p->fallAt >= 0 && rushT >= p->fallAt) { p->state = 1; p->shake = 0.7f; }
    else if (p->state == 1) { p->shake -= dt; if (p->shake <= 0) { p->state = 2; p->dropV = 0; } }
    else if (p->state == 2) { p->dropV += 35.0f * dt; p->dropY -= p->dropV * dt; if (p->dropY < -60) p->state = 3; }
  }
}

// ---------- physics ----------
static void movePlayer(float dt) {
  float prevY = py;
  px += vx * dt; pz += vz * dt;
  for (int i = 0; i < np; i++) {
    Plat *p = &plats[i]; if (p->state == 3) continue;
    float top = platTop(i), bot = top - TH;
    if (py < top - 0.05f && py + PH > bot + 0.05f) {
      float dxp = px - p->x, dzp = pz - p->z;
      float ox = p->hw + PR - fabsf(dxp), oz = p->hd + PR - fabsf(dzp);
      if (ox > 0 && oz > 0) { if (ox < oz) px += (dxp > 0 ? ox : -ox); else pz += (dzp > 0 ? oz : -oz); }
    }
  }
  py += vy * dt; grounded = 0;
  for (int i = 0; i < np; i++) {
    Plat *p = &plats[i]; if (p->state == 3) continue;
    float top = platTop(i), bot = top - TH;
    if (fabsf(px - p->x) < p->hw + PR && fabsf(pz - p->z) < p->hd + PR) {
      if (vy <= 0 && prevY >= top - 0.05f && py <= top) { py = top; vy = 0; grounded = 1; gp = i; }
      else if (vy > 0 && prevY + PH <= bot + 0.05f && py + PH >= bot) { py = bot - PH; vy = 0; }
    }
  }
}

static void updatePlay(float dt, u32 kDown, u32 kHeld) {
  if (kHeld & KEY_L) cyaw -= 2.2f * dt;
  if (kHeld & KEY_R) cyaw += 2.2f * dt;

  circlePosition cp; hidCircleRead(&cp);
  float ix = cp.dx / 156.0f, iy = cp.dy / 156.0f;
  if (fabsf(ix) < 0.12f) ix = 0;
  if (fabsf(iy) < 0.12f) iy = 0;
  if (kHeld & KEY_DLEFT)  ix = -1;
  if (kHeld & KEY_DRIGHT) ix = 1;
  if (kHeld & KEY_DUP)    iy = 1;
  if (kHeld & KEY_DDOWN)  iy = -1;
  float il = hypotf(ix, iy); if (il > 1) { ix /= il; iy /= il; }
  float mx = cosf(cyaw) * ix - sinf(cyaw) * iy;
  float mz = -sinf(cyaw) * ix - cosf(cyaw) * iy;
  float ml = hypotf(mx, mz);
  if (stun > 0) { stun -= dt; mx = mz = 0; ml = 0; }
  if (ml > 0.1f) {
    fdx = mx / ml; fdz = mz / ml;
    float target = atan2f(mx, mz), diff = target - pyaw;
    while (diff > PI) diff -= 2 * PI;
    while (diff < -PI) diff += 2 * PI;
    pyaw += diff * fminf(1.0f, dt * 14.0f);
  }

  // dash
  if (dashCd > 0) dashCd -= dt;
  if ((kDown & KEY_A) && dashCd <= 0 && stun <= 0) {
    dashT = (cls == 0) ? 0.22f : 0.28f;
    dashCd = fmaxf(0.25f, ((cls == 0) ? 0.7f : 1.1f) - dashCdBase);
    if (cls == 0) vy = 0.5f;
    spawnParts(px, py + 0.4f, pz, 6, 0.8f, 0.95f, 1.0f, 2.0f);
  }
  // jump
  if (kDown & KEY_B) jumpBuf = 0.12f;
  if (jumpBuf > 0) jumpBuf -= dt;
  if (grounded) { coyote = 0.10f; airLeft = airMax; } else if (coyote > 0) coyote -= dt;
  if (jumpBuf > 0 && stun <= 0) {
    if (coyote > 0) { vy = 10.5f; coyote = 0; jumpBuf = 0; grounded = 0; spawnParts(px, py, pz, 4, 1, 1, 1, 1.5f); }
    else if (airLeft > 0) { vy = 9.5f; airLeft--; jumpBuf = 0; spawnParts(px, py + 0.2f, pz, 8, 0.7f, 1, 0.8f, 2.5f); }
  }

  if (dashT > 0) {
    dashT -= dt;
    float ds = (cls == 0) ? 15.0f : 12.5f;
    vx = fdx * ds; vz = fdz * ds;
    if (cls == 0) vy = 0.3f; else vy -= 30.0f * dt;
    if (((int)(animT * 60)) % 3 == 0) spawnParts(px, py + 0.4f, pz, 1, 0.6f, 0.9f, 1.0f, 0.5f);
  } else {
    float sp = 6.2f * spdMul;
    float k = fminf(1.0f, dt * (grounded ? 14.0f : 6.0f));
    vx += (mx * sp - vx) * k; vz += (mz * sp - vz) * k;
    vy -= 30.0f * dt;
    if (!(kHeld & KEY_B) && vy > 0) vy -= 38.0f * dt;
    if (vy < -32.0f) vy = -32.0f;
  }

  // carried down by a falling platform
  if (grounded && gp >= 0 && plats[gp].state == 2) py = platTop(gp);
  movePlayer(dt);

  // pads
  if (grounded) {
    for (int i = 0; i < nPads; i++) {
      if (pads[i].plat != gp) continue;
      float wx = plats[gp].x + pads[i].dx, wz = plats[gp].z + pads[i].dz;
      if (hypotf(px - wx, pz - wz) < 0.7f) { vy = 17.0f; grounded = 0; coyote = 0; spawnParts(wx, py, wz, 10, 0.2f, 0.9f, 1.0f, 3.0f); }
    }
  }
  // mines
  for (int i = 0; i < nm; i++) {
    if (!mines[i].alive || plats[mines[i].plat].state == 3) continue;
    float wx = plats[mines[i].plat].x + mines[i].dx, wz = plats[mines[i].plat].z + mines[i].dz;
    float top = platTop(mines[i].plat);
    if (hypotf(px - wx, pz - wz) < 0.55f && fabsf(py - top) < 0.6f) {
      if (shield) {
        shield = 0; stun = 0.7f; mines[i].alive = 0; vy = 7.0f; vx = (px - wx) * 8; vz = (pz - wz) * 8;
        spawnParts(wx, top + 0.3f, wz, 16, 1.0f, 0.5f, 0.2f, 4.0f);
      } else { die(); return; }
    }
  }
  // gifts
  int remaining = 0;
  for (int i = 0; i < ng; i++) {
    Gift *g = &gifts[i]; if (g->got) continue;
    if (plats[g->plat].state == 3) { g->got = 1; continue; }
    float gx = plats[g->plat].x + g->dx, gz = plats[g->plat].z + g->dz, gy = platTop(g->plat) + 0.8f;
    if (hypotf(px - gx, pz - gz) < 0.85f && fabsf(py + 0.45f - gy) < 1.0f) {
      g->got = 1; if (g->gold) goldGot++;
      spawnParts(gx, gy, gz, 10, g->gold ? 1.0f : 1.0f, g->gold ? 0.85f : 0.45f, g->gold ? 0.1f : 0.75f, 3.5f);
      dirty = 1;
    } else if (!g->gold) remaining++;
  }
  if (phase == P_COLLECT && remaining == 0 && !beaconOn) { beaconOn = 1; dirty = 1; }
  if (phase == P_COLLECT && beaconOn) {
    float bx = plats[beaconP].x, bz = plats[beaconP].z;
    if (hypotf(px - bx, pz - bz) < 1.1f && fabsf(py - platTop(beaconP)) < 2.0f) startRush();
  }
  if (phase == P_RUSH) {
    updateCollapse(dt);
    if (hypotf(px - plats[exitP].x, pz - plats[exitP].z) < 1.4f && fabsf(py - platTop(exitP)) < 2.0f) { finishLevel(); return; }
  }

  // enemies
  for (int i = 0; i < ne; i++) {
    Enemy *e = &en[i];
    if (e->type == 2) {
      float dx = px - e->x, dy = (py + 0.5f) - e->y, dz = pz - e->z;
      float d = sqrtf(dx * dx + dy * dy + dz * dz); if (d < 0.01f) d = 0.01f;
      float sp = (1.6f + 0.4f * enemySpd) * (d < 30 ? 1.0f : 0.3f);
      e->x += dx / d * sp * dt; e->y += dy / d * sp * dt; e->z += dz / d * sp * dt; e->t += dt;
      if (d < 0.8f) { die(); return; }
      continue;
    }
    Plat *p = &plats[e->plat]; if (p->state == 3) continue;
    float top = platTop(e->plat);
    float dx = px - e->x, dz = pz - e->z, d = hypotf(dx, dz);
    float sp = ((e->type == 0) ? 1.7f : 1.3f) * enemySpd;
    int chase = (d < 8.0f && fabsf(py - top) < 2.5f);
    if (chase) {
      e->dx = dx / (d + 0.001f); e->dz = dz / (d + 0.001f);
      if (e->type == 1 && d < 3.5f) sp = 3.4f * enemySpd;
    } else {
      e->w -= dt;
      if (e->w <= 0) { float a = frand() * 2 * PI; e->dx = cosf(a); e->dz = sinf(a); e->w = 1.0f + frand() * 2.0f; }
      sp *= 0.5f;
    }
    e->x += e->dx * sp * dt; e->z += e->dz * sp * dt;
    float x0 = p->x - (p->hw - 0.4f), x1 = p->x + (p->hw - 0.4f), z0 = p->z - (p->hd - 0.4f), z1 = p->z + (p->hd - 0.4f);
    if (e->x < x0) { e->x = x0; e->dx = fabsf(e->dx); } if (e->x > x1) { e->x = x1; e->dx = -fabsf(e->dx); }
    if (e->z < z0) { e->z = z0; e->dz = fabsf(e->dz); } if (e->z > z1) { e->z = z1; e->dz = -fabsf(e->dz); }
    e->t += dt;
    e->y = top + 0.4f + ((e->type == 1) ? fabsf(sinf(e->t * 5.0f)) * 0.9f : 0.0f);
    if (hypotf(px - e->x, pz - e->z) < 0.75f && fabsf((py + 0.45f) - e->y) < 0.95f) { die(); return; }
  }

  if (py < deathY) { die(); return; }
}

static void updateParts(float dt) {
  for (int i = 0; i < MAXPART; i++) {
    Part *p = &parts[i]; if (p->life <= 0) continue;
    p->life -= dt; p->vy -= 12.0f * dt;
    p->x += p->vx * dt; p->y += p->vy * dt; p->z += p->vz * dt;
  }
}

// ---------- drawing ----------
static void dm(int first, int cnt, float x, float y, float z, float sx, float sy, float sz, float yaw,
               float r, float g, float b) {
  C3D_Mtx m, mvp;
  Mtx_Identity(&m);
  Mtx_Translate(&m, x, y, z, true);
  if (yaw != 0) Mtx_RotateY(&m, yaw, true);
  Mtx_Scale(&m, sx, sy, sz);
  Mtx_Multiply(&mvp, &gvp, &m);
  C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, uProj, &mvp);
  C3D_FVUnifSet(GPU_VERTEX_SHADER, uTint, r, g, b, 1.0f);
  C3D_DrawArrays(GPU_TRIANGLES, first, cnt);
}
#define DC(x,y,z,sx,sy,sz,yaw,r,g,b) dm(CUBE_OFF, 36, x,y,z,sx,sy,sz,yaw,r,g,b)
#define DO(x,y,z,sx,sy,sz,yaw,r,g,b) dm(OCT_OFF, 24, x,y,z,sx,sy,sz,yaw,r,g,b)

static void part(float X, float Y, float Z, float yaw, float ox, float oy, float oz,
                 float sx, float sy, float sz, float r, float g, float b) {
  float c = cosf(yaw), s = sinf(yaw);
  DC(X + ox * c + oz * s, Y + oy, Z - ox * s + oz * c, sx, sy, sz, yaw, r, g, b);
}

static float groundBelow(float x, float y, float z) {
  float best = -1e9f;
  for (int i = 0; i < np; i++) {
    if (plats[i].state == 3) continue;
    Plat *p = &plats[i];
    if (fabsf(x - p->x) < p->hw && fabsf(z - p->z) < p->hd) {
      float t = platTop(i); if (t <= y + 0.15f && t > best) best = t;
    }
  }
  return best;
}

static void drawPlayer(void) {
  float sp = hypotf(vx, vz), sw = sinf(animT * 14.0f) * fminf(sp / 6.0f, 1.0f) * (grounded ? 1.0f : 0.0f);
  float bob = fabsf(sw) * 0.06f;
  float stretch = dashT > 0 ? 1.5f : 1.0f;
  float sq = (!grounded && vy > 1) ? 1.12f : ((!grounded && vy < -6) ? 1.15f : 1.0f);
  float br, bg, bb, hr, hg, hb;
  if (cls == 0) { br = .20f; bg = .80f; bb = .95f; hr = .90f; hg = .95f; hb = 1.0f; }
  else          { br = 1.0f; bg = .55f; bb = .15f; hr = 1.0f; hg = .85f; hb = .70f; }
  if (stun > 0 && ((int)(animT * 20) & 1)) { br = bg = bb = 1.0f; }
  float gy = groundBelow(px, py, pz);
  if (gy > -1e8f) { float s = 0.8f / (1.0f + (py - gy) * 0.25f); dm(CUBE_OFF, 36, px, gy + 0.03f, pz, s, 0.02f, s, 0, 0, 0, 0); }
  part(px, py, pz, pyaw, 0, 0.40f + bob, 0, 0.50f, 0.50f * sq, 0.42f * stretch, br, bg, bb);
  part(px, py, pz, pyaw, 0, 0.90f + bob, 0, 0.46f, 0.42f, 0.44f, hr, hg, hb);
  part(px, py, pz, pyaw, -0.11f, 0.94f + bob, 0.23f, 0.09f, 0.10f, 0.06f, 0.05f, 0.05f, 0.10f);
  part(px, py, pz, pyaw,  0.11f, 0.94f + bob, 0.23f, 0.09f, 0.10f, 0.06f, 0.05f, 0.05f, 0.10f);
  part(px, py, pz, pyaw, -0.14f, 0.08f, sw * 0.12f, 0.17f, 0.14f, 0.22f, br * 0.6f, bg * 0.6f, bb * 0.6f);
  part(px, py, pz, pyaw,  0.14f, 0.08f, -sw * 0.12f, 0.17f, 0.14f, 0.22f, br * 0.6f, bg * 0.6f, bb * 0.6f);
  if (cls == 1) part(px, py, pz, pyaw, 0, 1.15f + bob, 0, 0.50f, 0.10f, 0.48f, 0.9f, 0.15f, 0.15f);
  else          part(px, py, pz, pyaw, 0, 0.99f + bob, 0.22f, 0.40f, 0.10f, 0.08f, 0.10f, 0.25f, 0.45f);
}

static void drawEnemy(Enemy *e) {
  float yaw = atan2f(e->dx, e->dz);
  if (e->type == 0) {
    float sw = sinf(e->t * 10.0f) * 0.1f;
    part(e->x, e->y, e->z, yaw, 0, 0.0f, 0, 0.70f, 0.65f, 0.70f, 0.90f, 0.20f, 0.20f);
    part(e->x, e->y, e->z, yaw, -0.18f, 0.12f, 0.36f, 0.16f, 0.16f, 0.06f, 1, 1, 1);
    part(e->x, e->y, e->z, yaw,  0.18f, 0.12f, 0.36f, 0.16f, 0.16f, 0.06f, 1, 1, 1);
    part(e->x, e->y, e->z, yaw, -0.18f, 0.12f, 0.40f, 0.07f, 0.09f, 0.04f, 0, 0, 0);
    part(e->x, e->y, e->z, yaw,  0.18f, 0.12f, 0.40f, 0.07f, 0.09f, 0.04f, 0, 0, 0);
    part(e->x, e->y, e->z, yaw, -0.22f, 0.42f, 0, 0.12f, 0.22f, 0.12f, 1.0f, 0.8f, 0.3f);
    part(e->x, e->y, e->z, yaw,  0.22f, 0.42f, 0, 0.12f, 0.22f, 0.12f, 1.0f, 0.8f, 0.3f);
    part(e->x, e->y, e->z, yaw, -0.2f, -0.38f, sw, 0.2f, 0.12f, 0.24f, 0.5f, 0.1f, 0.1f);
    part(e->x, e->y, e->z, yaw,  0.2f, -0.38f, -sw, 0.2f, 0.12f, 0.24f, 0.5f, 0.1f, 0.1f);
  } else if (e->type == 1) {
    float hop = fabsf(sinf(e->t * 5.0f)), st = 1.0f + hop * 0.25f;
    part(e->x, e->y, e->z, yaw, 0, 0.1f, 0, 0.65f / st, 0.85f * st, 0.65f / st, 0.65f, 0.3f, 0.95f);
    part(e->x, e->y, e->z, yaw, -0.16f, 0.30f, 0.33f, 0.14f, 0.14f, 0.05f, 1.0f, 0.95f, 0.2f);
    part(e->x, e->y, e->z, yaw,  0.16f, 0.30f, 0.33f, 0.14f, 0.14f, 0.05f, 1.0f, 0.95f, 0.2f);
    part(e->x, e->y, e->z, yaw, 0, 0.0f, 0.34f, 0.40f, 0.10f, 0.05f, 0.1f, 0.0f, 0.2f);
    part(e->x, e->y, e->z, yaw, 0, -0.5f, 0, 0.45f, 0.10f, 0.45f, 0.3f, 0.3f, 0.35f);
  } else {
    float pl = 0.9f + sinf(e->t * 6.0f) * 0.12f;
    DO(e->x, e->y, e->z, pl, pl * 1.3f, pl, e->t * 2.0f, 1.0f, 0.3f, 0.8f);
    for (int k = 0; k < 3; k++) {
      float a = e->t * 3.0f + k * 2.094f;
      DC(e->x + cosf(a) * 0.8f, e->y + sinf(a * 2) * 0.2f, e->z + sinf(a) * 0.8f, 0.18f, 0.18f, 0.18f, a, 1.0f, 0.85f, 0.4f);
    }
  }
}

static void drawWorldObjects(void) {
  // platforms: batch consecutive solid ones in a single draw call
  C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, uProj, &gvp);
  C3D_FVUnifSet(GPU_VERTEX_SHADER, uTint, 1, 1, 1, 1);
  int i = 0;
  while (i < np) {
    if (plats[i].state == 0) {
      int j = i; while (j < np && plats[j].state == 0) j++;
      C3D_DrawArrays(GPU_TRIANGLES, PLAT_OFF + i * PLATV, (j - i) * PLATV);
      i = j;
    } else {
      if (plats[i].state != 3) {
        C3D_Mtx m, mvp; Mtx_Identity(&m);
        float jx = (plats[i].state == 1) ? sinf(animT * 70.0f + i) * 0.07f : 0.0f;
        Mtx_Translate(&m, jx, plats[i].dropY, 0, true);
        Mtx_Multiply(&mvp, &gvp, &m);
        C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, uProj, &mvp);
        if (plats[i].state == 1) C3D_FVUnifSet(GPU_VERTEX_SHADER, uTint, 1.5f, 1.0f, 0.7f, 1);
        else C3D_FVUnifSet(GPU_VERTEX_SHADER, uTint, 1, 1, 1, 1);
        C3D_DrawArrays(GPU_TRIANGLES, PLAT_OFF + i * PLATV, PLATV);
      }
      i++;
    }
  }

  // floating crystals
  for (int k = 0; k < MAXDECO; k++) {
    float c[3]; hsv(deco[k].h, 0.5f, 0.75f, c);
    DO(deco[k].x, deco[k].y + sinf(animT * 0.6f + k) * 0.8f, deco[k].z, deco[k].s, deco[k].s * 2.2f, deco[k].s, animT * 0.3f + k, c[0], c[1], c[2]);
  }

  // beacon
  {
    float bx = plats[beaconP].x, bz = plats[beaconP].z, bt = platTop(beaconP);
    if (plats[beaconP].state != 3) {
      DC(bx, bt + 0.15f, bz, 0.9f, 0.3f, 0.9f, animT, 0.5f, 0.4f, 0.15f);
      if (phase == P_COLLECT && beaconOn) {
        float pl = 0.8f + sinf(animT * 5.0f) * 0.2f;
        DC(bx, bt + 3.3f, bz, 0.35f, 6.0f, 0.35f, 0, pl, pl, 0.6f * pl);
        DO(bx, bt + 6.7f + sinf(animT * 3.0f) * 0.2f, bz, 0.9f, 1.4f, 0.9f, animT * 2.0f, 1.0f, 0.95f, 0.5f);
      }
    }
  }
  // exit portal
  {
    float ex = plats[exitP].x, ez = plats[exitP].z, et = platTop(exitP);
    float br = (phase == P_RUSH) ? 1.0f : 0.35f;
    DC(ex - 0.9f, et + 1.1f, ez, 0.25f, 2.2f, 0.25f, 0, 0.2f * br, 1.0f * br, 0.5f * br);
    DC(ex + 0.9f, et + 1.1f, ez, 0.25f, 2.2f, 0.25f, 0, 0.2f * br, 1.0f * br, 0.5f * br);
    DC(ex, et + 2.3f, ez, 2.05f, 0.25f, 0.25f, 0, 0.2f * br, 1.0f * br, 0.5f * br);
    DO(ex, et + 1.2f, ez, 0.8f, 1.2f, 0.8f, animT * 3.0f, 0.4f * br, 1.0f * br, 0.7f * br);
  }
  // jump pads
  for (int k = 0; k < nPads; k++) {
    int pl = pads[k].plat; if (plats[pl].state == 3) continue;
    float wx = plats[pl].x + pads[k].dx, wz = plats[pl].z + pads[k].dz, t = platTop(pl);
    DC(wx, t + 0.07f, wz, 1.0f, 0.14f, 1.0f, 0, 0.2f, 0.9f, 1.0f);
    DC(wx, t + 0.17f, wz, 0.5f, 0.06f, 0.5f, animT * 2.0f, 1, 1, 1);
  }
  // mines
  for (int k = 0; k < nm; k++) {
    if (!mines[k].alive || plats[mines[k].plat].state == 3) continue;
    float wx = plats[mines[k].plat].x + mines[k].dx, wz = plats[mines[k].plat].z + mines[k].dz, t = platTop(mines[k].plat);
    float bl = (((int)(animT * 3.0f + k)) & 1) ? 1.0f : 0.35f;
    DC(wx, t + 0.06f, wz, 0.9f, 0.12f, 0.9f, 0, 0.22f, 0.22f, 0.28f);
    DC(wx, t + 0.16f, wz, 0.3f, 0.12f, 0.3f, 0, bl, 0.1f, 0.1f);
  }
  // gifts
  for (int k = 0; k < ng; k++) {
    Gift *g = &gifts[k]; if (g->got || plats[g->plat].state == 3) continue;
    float wx = plats[g->plat].x + g->dx, wz = plats[g->plat].z + g->dz;
    float wy = platTop(g->plat) + 0.8f + sinf(animT * 3.0f + k) * 0.15f;
    if (g->gold) DO(wx, wy, wz, 0.65f, 0.85f, 0.65f, animT * 2.5f + k, 1.0f, 0.85f, 0.1f);
    else         DO(wx, wy, wz, 0.50f, 0.65f, 0.50f, animT * 2.0f + k, 1.0f, 0.45f, 0.75f);
  }
  for (int k = 0; k < ne; k++) drawEnemy(&en[k]);
  drawPlayer();
  for (int k = 0; k < MAXPART; k++) {
    Part *p = &parts[k]; if (p->life <= 0) continue;
    float s = p->sz * fminf(1.0f, p->life * 2.0f);
    DC(p->x, p->y, p->z, s, s, s, 0, p->r, p->g, p->b);
  }
}

static void renderEye(C3D_RenderTarget *t, float side, float iod) {
  C3D_RenderTargetClear(t, C3D_CLEAR_ALL, 0x0B0818FF, 0);
  C3D_FrameDrawOn(t);
  C3D_Mtx proj, view, sview, vp;
  Mtx_PerspStereoTilt(&proj, C3D_AngleFromDegrees(55.0f), C3D_AspectRatioTop, 0.2f, 400.0f, side * iod, 12.0f, false);
  float dist = 8.5f, hgt = 5.0f;
  float ex = camX + sinf(cyaw) * dist, ey = camY + hgt, ez = camZ + cosf(cyaw) * dist;
  Mtx_LookAt(&view, FVec3_New(ex, ey, ez), FVec3_New(camX, camY + 0.5f, camZ), FVec3_New(0, 1, 0), false);
  Mtx_LookAt(&sview, FVec3_New(0, 0, 0), FVec3_New(camX - ex, camY + 0.5f - ey, camZ - ez), FVec3_New(0, 1, 0), false);
  // sky (stars follow the camera)
  Mtx_Multiply(&gvp, &proj, &sview);
  C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, uProj, &gvp);
  C3D_FVUnifSet(GPU_VERTEX_SHADER, uTint, 1, 1, 1, 1);
  C3D_DrawArrays(GPU_TRIANGLES, STAR_OFF, MAXSTAR * 36);
  // world
  Mtx_Multiply(&vp, &proj, &view);
  gvp = vp;
  drawWorldObjects();
}

static void drawBottom(void) {
  printf("\x1b[2J");
  switch (state) {
    case S_TITLE:
      printf("\n  N U L L S C A P E   3 D S\n\n");
      printf("  Class: < %s >  (Left/Right)\n", clsName[cls]);
      printf("  %s\n\n", cls == 0 ? "Diver: air dive (A)" : "Charger: long dash, survives 1 mine");
      printf("  Circle Pad move, B jump, A dash\n  L/R camera, 3D slider = 3D\n\n  A = start    START = exit\n");
      break;
    case S_PLAY: {
      int rem = 0; for (int i = 0; i < ng; i++) if (!gifts[i].got && !gifts[i].gold) rem++;
      printf("\n  Level %d   %s\n  Golden gifts: %d   Wallet: %d\n\n", level, clsName[cls], goldGot, wallet);
      if (phase == P_COLLECT && !beaconOn) printf("  Collect gifts: %d left\n", rem);
      else if (phase == P_COLLECT) printf("  Reach the BEACON (gold platform)!\n");
      else printf("  RUSH! Grab gold, reach the green EXIT!\n");
      printf("\n  B jump  A dash  L/R camera\n");
      break; }
    case S_VOTE:
      printf("\n  VOTE (Up/Down, A to pick)\n\n");
      for (int i = 0; i < 3; i++) printf("  %s %s\n", i == vsel ? ">" : " ", voteName[vopt[i]]);
      break;
    case S_SHOP:
      printf("\n  SHOP   Gold: %d\n\n", wallet);
      printf("  %s Speed +10%%        (3)\n", shopSel == 0 ? ">" : " ");
      printf("  %s Extra air jump     (4)\n", shopSel == 1 ? ">" : " ");
      printf("  %s Dash cooldown -0.1 (3)\n", shopSel == 2 ? ">" : " ");
      printf("  %s Leave\n", shopSel == 3 ? ">" : " ");
      break;
    case S_OVER:
      printf("\n  YOU DIED on level %d\n\n  A = back to title\n", level);
      break;
  }
}

int main(void) {
  gfxInitDefault();
  osSetSpeedupEnable(true);
  C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);

  C3D_RenderTarget *topL = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
  C3D_RenderTargetSetOutput(topL, GFX_TOP, GFX_LEFT, DISPLAY_TRANSFER_FLAGS);
  C3D_RenderTarget *topR = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
  C3D_RenderTargetSetOutput(topR, GFX_TOP, GFX_RIGHT, DISPLAY_TRANSFER_FLAGS);
  consoleInit(GFX_BOTTOM, NULL);

  vsh_dvlb = DVLB_ParseFile((u32 *)vshader_shbin, vshader_shbin_size);
  shaderProgramInit(&program);
  shaderProgramSetVsh(&program, &vsh_dvlb->DVLE[0]);
  C3D_BindProgram(&program);
  uProj = shaderInstanceGetUniformLocation(program.vertexShader, "projection");
  uTint = shaderInstanceGetUniformLocation(program.vertexShader, "tint");

  C3D_AttrInfo *ai = C3D_GetAttrInfo(); AttrInfo_Init(ai);
  AttrInfo_AddLoader(ai, 0, GPU_FLOAT, 3);
  AttrInfo_AddLoader(ai, 1, GPU_FLOAT, 4);

  vbo = (Vtx *)linearAlloc(VBO_VERTS * sizeof(Vtx));
  C3D_BufInfo *bi = C3D_GetBufInfo(); BufInfo_Init(bi);
  BufInfo_Add(bi, vbo, sizeof(Vtx), 2, 0x10);

  C3D_TexEnv *env = C3D_GetTexEnv(0);
  C3D_TexEnvInit(env);
  C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR, 0, 0);
  C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
  C3D_CullFace(GPU_CULL_NONE);

  srand(time(NULL));
  // static meshes: unit cube, octahedron, stars
  vc = CUBE_OFF; { float w[3] = { 1, 1, 1 }; emitBox(0, 0, 0, 0.5f, 0.5f, 0.5f, w, w, 1); }
  vc = OCT_OFF; emitOcta();
  vc = STAR_OFF;
  for (int s = 0; s < MAXSTAR; s++) {
    float th = frand() * 2 * PI, u = frand() * 2 - 1, rr = sqrtf(1 - u * u), b = 0.55f + frand() * 0.45f;
    float c[3] = { b, b, fminf(1.0f, b + 0.2f) }, sz = 0.5f + frand() * 0.8f;
    emitBox(cosf(th) * rr * 150, u * 150, sinf(th) * rr * 150, sz, sz, sz, c, c, 1);
  }

  level = 1; cls = 0; airMax = 0;
  newLevel();
  state = S_TITLE;

  u64 last = osGetTime(); int frame = 0, lastStereo = -1;
  while (aptMainLoop()) {
    hidScanInput();
    u32 kDown = hidKeysDown(), kHeld = hidKeysHeld();
    if (kDown & KEY_START) break;
    if (kDown) dirty = 1;

    u64 now = osGetTime(); float dt = (now - last) / 1000.0f; last = now;
    if (dt < 0.001f) dt = 0.001f; if (dt > 0.033f) dt = 0.033f;
    animT += dt;

    switch (state) {
      case S_TITLE:
        if (kDown & (KEY_DLEFT | KEY_DRIGHT)) cls = 1 - cls;
        if (kDown & KEY_A) resetRun();
        cyaw += dt * 0.3f;
        break;
      case S_PLAY: updatePlay(dt, kDown, kHeld); break;
      case S_VOTE:
        if (kDown & KEY_DDOWN) vsel = (vsel + 1) % 3;
        if (kDown & KEY_DUP) vsel = (vsel + 2) % 3;
        if (kDown & KEY_A) { applyVote(vopt[vsel]); newLevel(); state = S_PLAY; }
        cyaw += dt * 0.3f;
        break;
      case S_SHOP:
        if (kDown & KEY_DDOWN) shopSel = (shopSel + 1) % 4;
        if (kDown & KEY_DUP) shopSel = (shopSel + 3) % 4;
        if (kDown & KEY_A) {
          if (shopSel == 3) nextStage();
          else if (shopSel == 0 && wallet >= 3) { wallet -= 3; spdMul += 0.10f; }
          else if (shopSel == 1 && wallet >= 4) { wallet -= 4; airMax++; }
          else if (shopSel == 2 && wallet >= 3) { wallet -= 3; dashCdBase += 0.1f; }
        }
        cyaw += dt * 0.3f;
        break;
      case S_OVER:
        if (kDown & KEY_A) state = S_TITLE;
        cyaw += dt * 0.3f;
        break;
    }
    updateParts(dt);

    // smooth camera
    float kx = 1.0f - expf(-dt * 8.0f), ky = 1.0f - expf(-dt * 4.0f);
    camX += (px - camX) * kx; camZ += (pz - camZ) * kx; camY += ((py + 1.0f) - camY) * ky;

    if (state == S_PLAY && ++frame % 15 == 0) dirty = 1;
    if (dirty) { drawBottom(); dirty = 0; }

    float slider = osGet3DSliderState();
    int stereo = slider > 0.02f;
    if (stereo != lastStereo) { gfxSet3D(stereo); lastStereo = stereo; }
    float iod = slider * 0.4f;

    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    if (needBake) {
      for (int i = 0; i < np; i++) bakePlat(i);
      GSPGPU_FlushDataCache(vbo, VBO_VERTS * sizeof(Vtx));
      needBake = 0;
    }
    renderEye(topL, -1.0f, iod);
    if (stereo) renderEye(topR, 1.0f, iod);
    C3D_FrameEnd(0);
  }

  linearFree(vbo);
  shaderProgramFree(&program);
  DVLB_Free(vsh_dvlb);
  C3D_Fini();
  gfxExit();
  return 0;
}
