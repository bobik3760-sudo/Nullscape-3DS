// Nullscape 3DS - tile-corridor edition (citro3d).
// Checkered corridors over a dark ocean. Collect gifts -> reach the light Beacon on the altar
// -> Rush: tiles crumble toward the Exit while Golden Gifts appear.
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
#define CELL 1.25f
#define GW 56
#define GH 56
#define PR 0.30f
#define PH 0.90f
#define MAXG 60
#define MAXM 40
#define MAXPAD 6
#define MAXE 24
#define MAXPART 64
#define MAXCORAL 34
#define OCEAN_N 16
#define OCEAN_S 24.0f
#define OCEAN_Y -9.0f
#define DEATH_Y -10.0f
#define OCEANV (OCEAN_N * OCEAN_N * 6)
#define CORALV (MAXCORAL * 3 * 24)
#define CELLV_MAX 26000
#define CUBE_OFF 0
#define OCT_OFF 36
#define QUAD_OFF 60
#define OCEAN_OFF 66
#define CORAL_OFF (OCEAN_OFF + OCEANV)
#define CELL_OFF (CORAL_OFF + CORALV)
#define VBO_VERTS (CELL_OFF + CELLV_MAX)
#define RND(n) (rand() % (n))

enum { S_TITLE, S_PLAY, S_VOTE, S_SHOP, S_OVER };
enum { P_COLLECT, P_RUSH };
enum { C_NONE, C_FLOOR, C_BLOCK, C_ALTAR, C_EXIT };

typedef struct { float x, y, z, r, g, b, a; } Vtx;
typedef struct { int ix, iz, got, gold; } Gift;
typedef struct { int ix, iz, alive; } Spot;
typedef struct { int type; float x, y, z, dx, dz, t, w; } Enemy;   // 0 chaser, 1 springer, 2 orb
typedef struct { float x, y, z, vx, vy, vz, life, r, g, b, sz; } Part;
typedef struct { int x, z, dir, budget; } Walker;

// ---------- GPU ----------
static Vtx *vbo; static int vc;
static C3D_Mtx gvp;
static int uProj, uTint;
static DVLB_s *vsh_dvlb; static shaderProgram_s program;

// ---------- world grid ----------
static unsigned char ctype[GH][GW], cstate[GH][GW], cedge[GH][GW], cdirty[GH][GW];
static float cdrop[GH][GW], cvel[GH][GW], cfall[GH][GW], ctimer[GH][GW];
static int cvs[GH][GW], cvn[GH][GW], dcen[GH][GW], dex[GH][GW];
static int cellVerts, exitX, exitZ, cenX = GW / 2, cenZ = GH / 2;
static int needBake = 1, needFlush = 0;
static float coral[MAXCORAL][3]; static int nCoral;

static Gift gifts[MAXG]; static int ng, ngReg, giftsGot;
static Spot mines[MAXM]; static int nm;
static Spot pads[MAXPAD]; static int nPads;
static Enemy en[MAXE]; static int ne;
static Part parts[MAXPART]; static int partHead;
static float trail[18][3]; static int trailN;

// ---------- player ----------
static float px, py, pz, vx, vy, vz, pyaw, fdx = 0, fdz = -1;
static int grounded, gcx, gcz;
static float coyote, jumpBuf, dashT, dashCd, stun;
static int airLeft, shield, cls;

// ---------- run state ----------
static int level, state, phase, goldGot, wallet, beaconOn, dirty = 1;
static float rushT, rushMax, animT, titleT, cyaw, camX, camY, camZ;
static int extraChasers, springers, orbs, airMax;
static float enemySpd = 1.0f, spdMul = 1.0f, collapseMul = 1.0f, dashCdBase = 0;
static int vopt[3], vsel, shopSel;

static const char *clsName[2] = { "Diver", "Charger" };
static const char *voteName[6] = {
  "Enemy: Chaser (+1)", "Enemy: Springer (+1)", "Enemy: Homing Orb (+1)",
  "Curse: Enemies faster", "Curse: You are slower", "Curse: Faster collapse"
};

static float frand(void) { return (rand() & 0x7fff) / 32768.0f; }
static float hash2(int x, int z) {
  unsigned h = (unsigned)x * 374761393u + (unsigned)z * 668265263u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return ((h ^ (h >> 16)) & 1023) / 1023.0f;
}
static int inGrid(int ix, int iz) { return ix >= 0 && iz >= 0 && ix < GW && iz < GH; }
static float wx(int i) { return (i - GW / 2 + 0.5f) * CELL; }
static int gi(float x) { return (int)floorf(x / CELL) + GW / 2; }
static float baseTop(int t) { return t == C_BLOCK ? 1.1f : (t == C_ALTAR ? 0.9f : 0.0f); }
static float cellTop(int ix, int iz) {
  if (!inGrid(ix, iz) || ctype[iz][ix] == C_NONE || cstate[iz][ix] == 3) return -1e9f;
  return baseTop(ctype[iz][ix]) + cdrop[iz][ix];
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
static void emitBox(float cx, float cy, float cz, float hx, float hy, float hz, const float *top, const float *side) {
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
  quad4(bt, side[0] * 0.45f, side[1] * 0.45f, side[2] * 0.45f);
}
static void emitOcta(float cx, float cy, float cz, float sx, float sy, float sz, float r, float g, float b) {
  static const float P[6][3] = { {.5f,0,0}, {-.5f,0,0}, {0,.5f,0}, {0,-.5f,0}, {0,0,.5f}, {0,0,-.5f} };
  static const int F[8][3] = { {2,0,4}, {2,4,1}, {2,1,5}, {2,5,0}, {3,4,0}, {3,1,4}, {3,5,1}, {3,0,5} };
  static const float sh[8] = { 1.0f, 0.85f, 0.75f, 0.92f, 0.55f, 0.50f, 0.45f, 0.60f };
  for (int f = 0; f < 8; f++)
    for (int k = 0; k < 3; k++)
      vtx(cx + P[F[f][k]][0] * sx, cy + P[F[f][k]][1] * sy, cz + P[F[f][k]][2] * sz, r * sh[f], g * sh[f], b * sh[f]);
}

// ---------- ocean + coral meshes ----------
static void oceanCol(int i, int j, float *o) {
  float n = hash2(i + 101, j + 57);
  float d = hypotf(i - OCEAN_N / 2, j - OCEAN_N / 2) / (OCEAN_N * 0.5f);
  float f = d * d; if (f > 1) f = 1;
  float r = 0.020f + 0.04f * n, g = 0.10f + 0.16f * n, b = 0.14f + 0.18f * n;
  o[0] = r + (0.027f - r) * f; o[1] = g + (0.086f - g) * f; o[2] = b + (0.125f - b) * f;
}
static void bakeOcean(void) {
  vc = OCEAN_OFF;
  for (int j = 0; j < OCEAN_N; j++)
    for (int i = 0; i < OCEAN_N; i++) {
      float c00[3], c10[3], c11[3], c01[3];
      oceanCol(i, j, c00); oceanCol(i + 1, j, c10); oceanCol(i + 1, j + 1, c11); oceanCol(i, j + 1, c01);
      float x0 = (i - OCEAN_N / 2) * OCEAN_S, x1 = x0 + OCEAN_S, z0 = (j - OCEAN_N / 2) * OCEAN_S, z1 = z0 + OCEAN_S;
      vtx(x0, 0, z0, c00[0], c00[1], c00[2]); vtx(x1, 0, z0, c10[0], c10[1], c10[2]); vtx(x1, 0, z1, c11[0], c11[1], c11[2]);
      vtx(x0, 0, z0, c00[0], c00[1], c00[2]); vtx(x1, 0, z1, c11[0], c11[1], c11[2]); vtx(x0, 0, z1, c01[0], c01[1], c01[2]);
    }
}
static void bakeCoral(void) {
  vc = CORAL_OFF;
  for (int i = 0; i < MAXCORAL; i++) {
    if (i < nCoral) {
      float *c = coral[i];
      emitOcta(c[0], c[1] + 0.5f, c[2], 0.40f, 1.5f, 0.40f, 0.80f, 0.06f, 0.22f);
      emitOcta(c[0] + 0.30f, c[1] + 0.3f, c[2] + 0.1f, 0.32f, 1.0f, 0.32f, 0.95f, 0.15f, 0.32f);
      emitOcta(c[0] - 0.25f, c[1] + 0.25f, c[2] - 0.1f, 0.30f, 0.9f, 0.30f, 0.65f, 0.05f, 0.25f);
    } else {
      for (int k = 0; k < 72; k++) vtx(0, -500, 0, 0, 0, 0);
    }
  }
}

// ---------- cells ----------
static void cellColors(int ix, int iz, float *top, float *side) {
  int t = ctype[iz][ix]; float n = hash2(ix, iz) * 0.08f;
  int purple = (((ix / 9) + (iz / 9) * 3) % 5) == 0, l = (ix + iz) & 1;
  side[0] = 0.06f; side[1] = 0.26f; side[2] = 0.25f;
  if (t == C_BLOCK)      { top[0] = 0.16f + n; top[1] = 0.52f + n; top[2] = 0.48f + n; }
  else if (t == C_ALTAR) {
    if (ix == cenX && iz == cenZ) { top[0] = 1.0f; top[1] = 0.85f; top[2] = 0.40f; }
    else { top[0] = 0.25f + n; top[1] = 0.62f + n; top[2] = 0.55f + n; }
  }
  else if (t == C_EXIT)  { if (l) { top[0] = 0.35f; top[1] = 1.0f; top[2] = 0.55f; } else { top[0] = 0.10f; top[1] = 0.55f; top[2] = 0.30f; } }
  else if (cedge[iz][ix] & 16) { top[0] = 0.10f + n; top[1] = 0.38f + n; top[2] = 0.36f + n; }
  else if (purple) {
    if (l) { top[0] = 0.78f + n; top[1] = 0.38f; top[2] = 0.95f; } else { top[0] = 0.05f; top[1] = 0.02f; top[2] = 0.09f; }
  } else {
    if (l) { top[0] = 0.84f + n; top[1] = 0.90f + n; top[2] = 0.86f + n; } else { top[0] = 0.05f; top[1] = 0.07f; top[2] = 0.08f; }
  }
}
static void bakeCell(int ix, int iz, float dx, float dy, int flash) {
  int t = ctype[iz][ix];
  float cx = wx(ix) + dx, cz = wx(iz), h = CELL * 0.5f;
  float top = baseTop(t) + dy, bot = -1.0f + dy;
  float tc[3], sc[3]; cellColors(ix, iz, tc, sc);
  if (flash) { tc[0] *= 1.5f; tc[1] *= 1.1f; tc[2] *= 0.7f; sc[0] *= 1.5f; sc[1] *= 1.1f; sc[2] *= 0.7f; }
  vc = cvs[iz][ix];
  float x0 = cx - h, x1 = cx + h, z0 = cz - h, z1 = cz + h;
  float tp[4][3] = { {x0,top,z0}, {x1,top,z0}, {x1,top,z1}, {x0,top,z1} };
  quad4(tp, tc[0], tc[1], tc[2]);
  int m = cedge[iz][ix];
  if (m & 1) { float q[4][3] = { {x0,bot,z0}, {x0,bot,z1}, {x0,top,z1}, {x0,top,z0} }; quad4(q, sc[0]*.65f, sc[1]*.65f, sc[2]*.65f); }
  if (m & 2) { float q[4][3] = { {x1,bot,z1}, {x1,bot,z0}, {x1,top,z0}, {x1,top,z1} }; quad4(q, sc[0]*.75f, sc[1]*.75f, sc[2]*.75f); }
  if (m & 4) { float q[4][3] = { {x1,bot,z0}, {x0,bot,z0}, {x0,top,z0}, {x1,top,z0} }; quad4(q, sc[0]*.60f, sc[1]*.60f, sc[2]*.60f); }
  if (m & 8) { float q[4][3] = { {x0,bot,z1}, {x1,bot,z1}, {x1,top,z1}, {x0,top,z1} }; quad4(q, sc[0]*.85f, sc[1]*.85f, sc[2]*.85f); }
}

// ---------- level generation ----------
static const int DX4[4] = { 1, 0, -1, 0 }, DZ4[4] = { 0, 1, 0, -1 };

static void stampCell(int x, int z) {
  if (x >= 1 && z >= 1 && x < GW - 1 && z < GH - 1 && ctype[z][x] == C_NONE) ctype[z][x] = C_FLOOR;
}
static void stamp(int cx, int cz, int r) {
  for (int dz = -r; dz <= r; dz++) for (int dx = -r; dx <= r; dx++) stampCell(cx + dx, cz + dz);
}
static void bfs(int sx, int sz, int (*dist)[GW]) {
  static int qx[GW * GH], qz[GW * GH];
  for (int z = 0; z < GH; z++) for (int x = 0; x < GW; x++) dist[z][x] = -1;
  int h = 0, t = 0; dist[sz][sx] = 0; qx[t] = sx; qz[t++] = sz;
  while (h < t) {
    int x = qx[h], z = qz[h++];
    for (int d = 0; d < 4; d++) {
      int nx = x + DX4[d], nz = z + DZ4[d];
      if (inGrid(nx, nz) && ctype[nz][nx] != C_NONE && dist[nz][nx] < 0) { dist[nz][nx] = dist[z][x] + 1; qx[t] = nx; qz[t++] = nz; }
    }
  }
}
static int innerCell(int x, int z) {
  for (int dz = -1; dz <= 1; dz++) for (int dx = -1; dx <= 1; dx++)
    if (!inGrid(x + dx, z + dz) || ctype[z + dz][x + dx] == C_NONE) return 0;
  return 1;
}
static void randCell(int minD, int maxD, int *ox, int *oz) {
  for (int t = 0; t < 600; t++) {
    int x = 1 + RND(GW - 2), z = 1 + RND(GH - 2);
    if (ctype[z][x] != C_FLOOR) continue;
    if (dcen[z][x] < minD || dcen[z][x] > maxD) continue;
    if (dex[z][x] < 3) continue;
    *ox = x; *oz = z; return;
  }
  *ox = cenX + 5; *oz = cenZ; if (ctype[*oz][*ox] == C_NONE) { *ox = cenX; *oz = cenZ; }
}

static void newLevel(void) {
  memset(ctype, 0, sizeof ctype); memset(cstate, 0, sizeof cstate); memset(cdirty, 0, sizeof cdirty);
  memset(cdrop, 0, sizeof cdrop); memset(cvel, 0, sizeof cvel); memset(ctimer, 0, sizeof ctimer);
  stamp(cenX, cenZ, 4);
  // winding checkered corridors, with branches
  Walker st[24]; int sp = 0, d0 = RND(4);
  for (int i = 0; i < 4; i++) { st[sp].x = cenX; st[sp].z = cenZ; st[sp].dir = (d0 + i) % 4; st[sp].budget = 34 + RND(14); sp++; }
  int guard = 0;
  while (sp > 0 && guard++ < 400) {
    Walker w = st[--sp]; int stuck = 0;
    while (w.budget > 0 && stuck < 4) {
      int seg = 5 + RND(8), moved = 0; if (seg > w.budget) seg = w.budget;
      for (int s = 0; s < seg; s++) {
        int nx = w.x + DX4[w.dir], nz = w.z + DZ4[w.dir];
        if (nx < 4 || nz < 4 || nx > GW - 5 || nz > GH - 5) break;
        w.x = nx; w.z = nz; stamp(w.x, w.z, 2); w.budget--; moved++;
      }
      stuck = moved ? 0 : stuck + 1;
      w.dir = (w.dir + ((rand() & 1) ? 1 : 3)) % 4;
      if (sp < 22 && w.budget > 10 && RND(100) < 45) {
        st[sp].x = w.x; st[sp].z = w.z; st[sp].dir = (w.dir + ((rand() & 1) ? 1 : 3)) % 4; st[sp].budget = w.budget / 2; sp++;
      }
    }
  }
  bfs(cenX, cenZ, dcen);
  // exit: farthest inner cell
  int best = -1; exitX = cenX; exitZ = cenZ;
  for (int z = 2; z < GH - 2; z++) for (int x = 2; x < GW - 2; x++)
    if (ctype[z][x] == C_FLOOR && innerCell(x, z) && dcen[z][x] > best) { best = dcen[z][x]; exitX = x; exitZ = z; }
  for (int dz = -1; dz <= 1; dz++) for (int dx = -1; dx <= 1; dx++) ctype[exitZ + dz][exitX + dx] = C_EXIT;
  for (int dz = -1; dz <= 1; dz++) for (int dx = -1; dx <= 1; dx++) ctype[cenZ + dz][cenX + dx] = C_ALTAR;
  bfs(exitX, exitZ, dex);
  // stone blocks
  int blocks = 6 + level;
  for (int i = 0; i < blocks; i++) {
    int x, z; randCell(6, 999, &x, &z);
    if (!innerCell(x, z)) continue;
    int clash = 0;
    for (int dz = -2; dz <= 2; dz++) for (int dx = -2; dx <= 2; dx++) if (inGrid(x + dx, z + dz) && ctype[z + dz][x + dx] == C_BLOCK) clash = 1;
    if (clash) continue;
    ctype[z][x] = C_BLOCK;
    if (RND(2) && ctype[z][x + 1] == C_FLOOR && innerCell(x + 1, z)) ctype[z][x + 1] = C_BLOCK;
  }
  // edges and vertex ranges
  cellVerts = 0;
  for (int z = 0; z < GH; z++) for (int x = 0; x < GW; x++) {
    cedge[z][x] = 0; cvs[z][x] = 0; cvn[z][x] = 0;
    int t = ctype[z][x]; if (t == C_NONE) continue;
    int rim = 0;
    for (int d = 0; d < 4; d++) {
      int nx = x + DX4[d], nz = z + DZ4[d];
      int nt = inGrid(nx, nz) ? ctype[nz][nx] : C_NONE;
      int bit = (d == 0) ? 2 : (d == 1) ? 8 : (d == 2) ? 1 : 4;   // +x, +z, -x, -z
      if (nt == C_NONE) { cedge[z][x] |= bit; rim = 1; }
      else if (baseTop(nt) < baseTop(t) - 0.01f) cedge[z][x] |= bit;
    }
    if (rim) cedge[z][x] |= 16;
    int sides = ((cedge[z][x] & 1) ? 1 : 0) + ((cedge[z][x] & 2) ? 1 : 0) + ((cedge[z][x] & 4) ? 1 : 0) + ((cedge[z][x] & 8) ? 1 : 0);
    int n = 6 + 6 * sides;
    if (cellVerts + n > CELLV_MAX) { ctype[z][x] = C_NONE; cedge[z][x] = 0; continue; }
    cvs[z][x] = CELL_OFF + cellVerts; cvn[z][x] = n; cellVerts += n;
  }
  // coral on exposed edges
  nCoral = 0;
  for (int tries = 0; tries < 800 && nCoral < MAXCORAL; tries++) {
    int x = 1 + RND(GW - 2), z = 1 + RND(GH - 2);
    if (ctype[z][x] != C_FLOOR || !(cedge[z][x] & 16)) continue;
    int d = RND(4), nx = x + DX4[d], nz = z + DZ4[d];
    if (ctype[nz][nx] != C_NONE) continue;
    coral[nCoral][0] = wx(x) + DX4[d] * CELL * 0.8f; coral[nCoral][1] = -0.6f; coral[nCoral][2] = wx(z) + DZ4[d] * CELL * 0.8f; nCoral++;
  }
  // gifts
  ngReg = 14 + level * 2; if (ngReg > 40) ngReg = 40; ng = ngReg; giftsGot = 0;
  for (int i = 0; i < ng; i++) { randCell(3, 999, &gifts[i].ix, &gifts[i].iz); gifts[i].got = 0; gifts[i].gold = 0; }
  nm = 6 + level; if (nm > MAXM) nm = MAXM;
  for (int i = 0; i < nm; i++) { randCell(5, 999, &mines[i].ix, &mines[i].iz); mines[i].alive = 1; }
  nPads = 3;
  for (int i = 0; i < nPads; i++) { randCell(4, 999, &pads[i].ix, &pads[i].iz); pads[i].alive = 1; }
  // player
  int sx, sz; randCell(6, 14, &sx, &sz);
  px = wx(sx); pz = wx(sz); py = 0; vx = vy = vz = 0; pyaw = 0; grounded = 1; gcx = sx; gcz = sz;
  coyote = jumpBuf = dashT = dashCd = stun = 0; airLeft = airMax; shield = (cls == 1);
  phase = P_COLLECT; goldGot = 0; rushT = 0; beaconOn = 0; trailN = 0; titleT = 3.0f;
  // enemies
  ne = 0;
  int total = 1 + extraChasers + springers + orbs; if (total > MAXE) total = MAXE;
  for (int i = 0; i < total; i++) {
    Enemy *e = &en[ne++]; memset(e, 0, sizeof *e);
    e->type = (i < 1 + extraChasers) ? 0 : (i < 1 + extraChasers + springers ? 1 : 2);
    if (e->type == 2) { float a = frand() * 2 * PI; e->x = px + cosf(a) * 12; e->z = pz + sinf(a) * 12; e->y = 5; }
    else { int ex, ez; randCell(7, 999, &ex, &ez); e->x = wx(ex); e->z = wx(ez); e->y = 0.4f; e->t = frand() * 6; e->dx = 1; }
  }
  memset(parts, 0, sizeof parts);
  needBake = 1;
  camX = px; camY = py + 1; camZ = pz; cyaw = 0.6f;
  dirty = 1;
}

static void bakeAll(void) {
  bakeCoral();
  for (int z = 0; z < GH; z++) for (int x = 0; x < GW; x++) if (ctype[z][x] != C_NONE) bakeCell(x, z, 0, 0, 0);
  GSPGPU_FlushDataCache(vbo, VBO_VERTS * sizeof(Vtx));
  needBake = 0; needFlush = 0;
}
static void rebakeMoving(void) {
  for (int z = 0; z < GH; z++) for (int x = 0; x < GW; x++) {
    if (!cdirty[z][x]) continue;
    cdirty[z][x] = 0;
    if (cstate[z][x] == 3) bakeCell(x, z, 0, -500.0f, 0);
    else bakeCell(x, z, (cstate[z][x] == 1) ? sinf(animT * 70.0f + x + z) * 0.06f : 0.0f, cdrop[z][x], cstate[z][x] == 1);
    needFlush = 1;
  }
  if (needFlush) { GSPGPU_FlushDataCache(&vbo[CELL_OFF], cellVerts * sizeof(Vtx)); needFlush = 0; }
}

// ---------- particles ----------
static void spawnParts(float x, float y, float z, int n, float r, float g, float b, float spd) {
  for (int i = 0; i < n; i++) {
    Part *p = &parts[partHead]; partHead = (partHead + 1) % MAXPART;
    float a = frand() * 2 * PI, e = frand() * spd;
    p->x = x; p->y = y; p->z = z; p->vx = cosf(a) * e; p->vz = sinf(a) * e; p->vy = frand() * spd + 1.5f;
    p->life = 0.6f + frand() * 0.4f; p->r = r; p->g = g; p->b = b; p->sz = 0.16f;
  }
}
static void updateParts(float dt) {
  for (int i = 0; i < MAXPART; i++) {
    Part *p = &parts[i]; if (p->life <= 0) continue;
    p->life -= dt; p->vy -= 12.0f * dt;
    p->x += p->vx * dt; p->y += p->vy * dt; p->z += p->vz * dt;
  }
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
  int maxD = 1;
  for (int z = 0; z < GH; z++) for (int x = 0; x < GW; x++) if (ctype[z][x] != C_NONE && dex[z][x] > maxD) maxD = dex[z][x];
  float k = fmaxf(0.12f, 0.22f - level * 0.006f) * collapseMul;
  for (int z = 0; z < GH; z++) for (int x = 0; x < GW; x++) {
    if (ctype[z][x] == C_NONE) continue;
    if (ctype[z][x] == C_EXIT) cfall[z][x] = -1.0f;
    else cfall[z][x] = 3.0f + (maxD - dex[z][x]) * k + hash2(x, z) * 0.5f;
  }
  rushMax = 3.5f + maxD * k;
  int golds = 8;
  for (int i = ng; i < ng + golds && i < MAXG; i++) {
    randCell(2, 999, &gifts[i].ix, &gifts[i].iz); gifts[i].got = 0; gifts[i].gold = 1;
  }
  ng += golds; if (ng > MAXG) ng = MAXG;
  spawnParts(wx(cenX), 1.0f, wx(cenZ), 30, 1.0f, 0.85f, 0.4f, 6.0f);
  dirty = 1;
}
static void updateCollapse(float dt) {
  rushT += dt;
  for (int z = 0; z < GH; z++) for (int x = 0; x < GW; x++) {
    if (ctype[z][x] == C_NONE) continue;
    int s = cstate[z][x];
    if (s == 0) { if (cfall[z][x] >= 0 && rushT >= cfall[z][x]) { cstate[z][x] = 1; ctimer[z][x] = 0.55f; cdirty[z][x] = 1; } }
    else if (s == 1) { ctimer[z][x] -= dt; cdirty[z][x] = 1; if (ctimer[z][x] <= 0) { cstate[z][x] = 2; cvel[z][x] = 0; } }
    else if (s == 2) {
      cvel[z][x] += 32.0f * dt; cdrop[z][x] -= cvel[z][x] * dt; cdirty[z][x] = 1;
      if (cdrop[z][x] < -40.0f) cstate[z][x] = 3;
    }
  }
}

// ---------- physics ----------
static void movePlayer(float dt) {
  float prevY = py;
  px += vx * dt; pz += vz * dt;
  int x0 = gi(px - PR), x1 = gi(px + PR), z0 = gi(pz - PR), z1 = gi(pz + PR);
  for (int iz = z0; iz <= z1; iz++) for (int ix = x0; ix <= x1; ix++) {
    float top = cellTop(ix, iz); if (top < -1e8f) continue;
    if (top > py + 0.12f) {
      float dxp = px - wx(ix), dzp = pz - wx(iz), h = CELL * 0.5f;
      float ox = h + PR - fabsf(dxp), oz = h + PR - fabsf(dzp);
      if (ox > 0 && oz > 0) { if (ox < oz) px += (dxp > 0 ? ox : -ox); else pz += (dzp > 0 ? oz : -oz); }
    }
  }
  py += vy * dt; grounded = 0;
  x0 = gi(px - PR); x1 = gi(px + PR); z0 = gi(pz - PR); z1 = gi(pz + PR);
  float bestTop = -1e9f; int bx = 0, bz = 0;
  for (int iz = z0; iz <= z1; iz++) for (int ix = x0; ix <= x1; ix++) {
    float top = cellTop(ix, iz); if (top < -1e8f) continue;
    if (top <= prevY + 0.12f && top > bestTop) { bestTop = top; bx = ix; bz = iz; }
  }
  if (bestTop > -1e8f && vy <= 0 && py <= bestTop) { py = bestTop; vy = 0; grounded = 1; gcx = bx; gcz = bz; }
}

static void updatePlay(float dt, u32 kDown, u32 kHeld) {
  if (titleT > 0) titleT -= dt;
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

  if (dashCd > 0) dashCd -= dt;
  if ((kDown & KEY_A) && dashCd <= 0 && stun <= 0) {
    dashT = (cls == 0) ? 0.22f : 0.28f;
    dashCd = fmaxf(0.25f, ((cls == 0) ? 0.7f : 1.1f) - dashCdBase);
    if (cls == 0) vy = 0.5f;
    spawnParts(px, py + 0.4f, pz, 6, 0.8f, 0.95f, 1.0f, 2.0f);
  }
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
  } else {
    float sp = 6.2f * spdMul;
    float k = fminf(1.0f, dt * (grounded ? 14.0f : 6.0f));
    vx += (mx * sp - vx) * k; vz += (mz * sp - vz) * k;
    vy -= 30.0f * dt;
    if (!(kHeld & KEY_B) && vy > 0) vy -= 38.0f * dt;
    if (vy < -32.0f) vy = -32.0f;
  }
  if (grounded && cstate[gcz][gcx] == 2) py = cellTop(gcx, gcz);   // ride a falling tile
  movePlayer(dt);

  // light trail
  if (dashT > 0 || hypotf(vx, vz) > 5.0f) {
    for (int i = 17; i > 0; i--) { trail[i][0] = trail[i - 1][0]; trail[i][1] = trail[i - 1][1]; trail[i][2] = trail[i - 1][2]; }
    trail[0][0] = px; trail[0][1] = py; trail[0][2] = pz; if (trailN < 18) trailN++;
  } else if (trailN > 0) trailN--;

  // jump pads
  if (grounded) {
    for (int i = 0; i < nPads; i++) {
      if (cstate[pads[i].iz][pads[i].ix] == 3) continue;
      float wxp = wx(pads[i].ix), wzp = wx(pads[i].iz);
      if (hypotf(px - wxp, pz - wzp) < 0.6f) { vy = 16.0f; grounded = 0; coyote = 0; spawnParts(wxp, py, wzp, 10, 0.2f, 0.9f, 1.0f, 3.0f); }
    }
  }
  // mines
  for (int i = 0; i < nm; i++) {
    if (!mines[i].alive || cstate[mines[i].iz][mines[i].ix] == 3) continue;
    float wxm = wx(mines[i].ix), wzm = wx(mines[i].iz), top = cellTop(mines[i].ix, mines[i].iz);
    if (hypotf(px - wxm, pz - wzm) < 0.5f && fabsf(py - top) < 0.6f) {
      if (shield) {
        shield = 0; stun = 0.7f; mines[i].alive = 0; vy = 7.0f; vx = (px - wxm) * 8; vz = (pz - wzm) * 8;
        spawnParts(wxm, top + 0.3f, wzm, 16, 0.8f, 0.3f, 1.0f, 4.0f);
      } else { die(); return; }
    }
  }
  // gifts
  giftsGot = 0;
  for (int i = 0; i < ng; i++) {
    Gift *g = &gifts[i];
    if (g->got) { if (!g->gold) giftsGot++; continue; }
    float top = cellTop(g->ix, g->iz);
    if (top < -1e8f) { g->got = 1; continue; }
    float gx = wx(g->ix), gz = wx(g->iz), gy = top + 0.8f;
    if (hypotf(px - gx, pz - gz) < 0.85f && fabsf(py + 0.45f - gy) < 1.0f) {
      g->got = 1; if (g->gold) goldGot++; else giftsGot++;
      spawnParts(gx, gy, gz, 10, g->gold ? 1.0f : 0.9f, g->gold ? 0.85f : 0.8f, g->gold ? 0.1f : 1.0f, 3.5f);
      dirty = 1;
    }
  }
  if (phase == P_COLLECT && giftsGot >= ngReg && !beaconOn) { beaconOn = 1; dirty = 1; }
  if (phase == P_COLLECT && beaconOn) {
    if (hypotf(px - wx(cenX), pz - wx(cenZ)) < 1.5f && fabsf(py - 0.9f) < 0.8f) startRush();
  }
  if (phase == P_RUSH) {
    updateCollapse(dt);
    if (hypotf(px - wx(exitX), pz - wx(exitZ)) < 1.5f && fabsf(py - cellTop(exitX, exitZ)) < 1.5f) { finishLevel(); return; }
    if (((int)(animT * 30)) % 4 == 0) spawnParts(wx(cenX) + (frand() - 0.5f), 1.0f, wx(cenZ) + (frand() - 0.5f), 1, 1.0f, 0.8f, 0.3f, 1.0f);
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
    int cx = gi(e->x), cz = gi(e->z);
    float top = cellTop(cx, cz);
    if (top < -1e8f) { e->y -= 12.0f * dt; continue; }
    float dx = px - e->x, dz = pz - e->z, d = hypotf(dx, dz);
    float sp = ((e->type == 0) ? 1.7f : 1.3f) * enemySpd;
    int chase = (d < 9.0f && fabsf(py - top) < 2.5f);
    if (chase) {
      e->dx = dx / (d + 0.001f); e->dz = dz / (d + 0.001f);
      if (e->type == 1 && d < 3.5f) sp = 3.4f * enemySpd;
    } else {
      e->w -= dt;
      if (e->w <= 0) { float a = frand() * 2 * PI; e->dx = cosf(a); e->dz = sinf(a); e->w = 1.0f + frand() * 2.0f; }
      sp *= 0.5f;
    }
    float nx = e->x + e->dx * sp * dt, nz = e->z + e->dz * sp * dt;
    int okx = 0, okz = 0;
    { int ix2 = gi(nx), iz2 = gi(e->z); if (inGrid(ix2, iz2) && (ctype[iz2][ix2] == C_FLOOR || ctype[iz2][ix2] == C_EXIT) && cstate[iz2][ix2] < 2) okx = 1; }
    { int ix2 = gi(e->x), iz2 = gi(nz); if (inGrid(ix2, iz2) && (ctype[iz2][ix2] == C_FLOOR || ctype[iz2][ix2] == C_EXIT) && cstate[iz2][ix2] < 2) okz = 1; }
    if (okx) e->x = nx; else e->dx = -e->dx;
    if (okz) e->z = nz; else e->dz = -e->dz;
    e->t += dt;
    e->y = top + 0.4f + ((e->type == 1) ? fabsf(sinf(e->t * 5.0f)) * 0.9f : 0.0f);
    if (hypotf(px - e->x, pz - e->z) < 0.75f && fabsf((py + 0.45f) - e->y) < 0.95f) { die(); return; }
  }
  if (py < DEATH_Y) { die(); return; }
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
  int x0 = gi(x - 0.2f), x1 = gi(x + 0.2f), z0 = gi(z - 0.2f), z1 = gi(z + 0.2f);
  for (int iz = z0; iz <= z1; iz++) for (int ix = x0; ix <= x1; ix++) {
    float t = cellTop(ix, iz); if (t > -1e8f && t <= y + 0.15f && t > best) best = t;
  }
  return best;
}

static void drawPlayer(void) {
  float sp = hypotf(vx, vz), sw = sinf(animT * 14.0f) * fminf(sp / 6.0f, 1.0f) * (grounded ? 1.0f : 0.0f);
  float bob = fabsf(sw) * 0.06f, stretch = dashT > 0 ? 1.5f : 1.0f;
  float sq = (!grounded && vy > 1) ? 1.12f : ((!grounded && vy < -6) ? 1.15f : 1.0f);
  float br, bg, bb, hr, hg, hb;
  if (cls == 0) { br = .96f; bg = .88f; bb = .96f; hr = 1.0f; hg = .96f; hb = 1.0f; }
  else          { br = 1.0f; bg = .62f; bb = .25f; hr = 1.0f; hg = .88f; hb = .75f; }
  if (stun > 0 && ((int)(animT * 20) & 1)) { br = bg = bb = 1.0f; }
  float gy = groundBelow(px, py, pz);
  if (gy > -1e8f) { float s = 0.8f / (1.0f + (py - gy) * 0.25f); dm(CUBE_OFF, 36, px, gy + 0.03f, pz, s, 0.02f, s, 0, 0, 0, 0); }
  part(px, py, pz, pyaw, 0, 0.40f + bob, 0, 0.50f, 0.50f * sq, 0.42f * stretch, br, bg, bb);
  part(px, py, pz, pyaw, 0, 0.90f + bob, 0, 0.46f, 0.42f, 0.44f, hr, hg, hb);
  float ear = sinf(animT * 6.0f) * 0.04f;
  part(px, py, pz, pyaw, -0.12f, 1.34f + bob, -0.03f - ear, 0.12f, 0.50f, 0.10f, hr, hg, hb);
  part(px, py, pz, pyaw,  0.12f, 1.34f + bob, -0.03f + ear, 0.12f, 0.50f, 0.10f, hr, hg, hb);
  part(px, py, pz, pyaw, -0.12f, 1.34f + bob, 0.02f - ear, 0.06f, 0.40f, 0.05f, 1.0f, 0.55f, 0.75f);
  part(px, py, pz, pyaw,  0.12f, 1.34f + bob, 0.02f + ear, 0.06f, 0.40f, 0.05f, 1.0f, 0.55f, 0.75f);
  part(px, py, pz, pyaw, -0.11f, 0.94f + bob, 0.23f, 0.09f, 0.10f, 0.06f, 0.05f, 0.05f, 0.10f);
  part(px, py, pz, pyaw,  0.11f, 0.94f + bob, 0.23f, 0.09f, 0.10f, 0.06f, 0.05f, 0.05f, 0.10f);
  part(px, py, pz, pyaw, -0.14f, 0.08f, sw * 0.12f, 0.17f, 0.14f, 0.22f, br * 0.7f, bg * 0.7f, bb * 0.7f);
  part(px, py, pz, pyaw,  0.14f, 0.08f, -sw * 0.12f, 0.17f, 0.14f, 0.22f, br * 0.7f, bg * 0.7f, bb * 0.7f);
  part(px, py, pz, pyaw, 0, 0.30f + bob, -0.26f, 0.16f, 0.16f, 0.14f, 1, 1, 1);   // tail
}

static void drawTrail(void) {
  for (int i = 0; i + 1 < trailN; i++) {
    float *a = trail[i], *b = trail[i + 1];
    float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2], len = sqrtf(dx * dx + dy * dy + dz * dz);
    if (len < 0.01f) continue;
    float f = 1.0f - (float)i / 18.0f, w = 0.05f + 0.07f * f;
    for (int k = 0; k < 2; k++) {
      float oy = (k == 0) ? 0.15f : 0.62f;
      DC((a[0] + b[0]) * 0.5f, (a[1] + b[1]) * 0.5f + oy, (a[2] + b[2]) * 0.5f, w, w, len * 1.15f, atan2f(dx, dz), 0.6f * f + 0.3f, 1.0f * f, 1.0f * f);
    }
  }
}

static void drawEnemy(Enemy *e) {
  float yaw = atan2f(e->dx, e->dz);
  if (e->type == 0) {
    float sw = sinf(e->t * 10.0f) * 0.1f;
    part(e->x, e->y, e->z, yaw, 0, 0.0f, 0, 0.75f, 0.70f, 0.75f, 0.10f, 0.04f, 0.16f);
    part(e->x, e->y, e->z, yaw, -0.18f, 0.12f, 0.38f, 0.16f, 0.14f, 0.05f, 0.95f, 0.35f, 1.0f);
    part(e->x, e->y, e->z, yaw,  0.18f, 0.12f, 0.38f, 0.16f, 0.14f, 0.05f, 0.95f, 0.35f, 1.0f);
    part(e->x, e->y, e->z, yaw, -0.22f, 0.45f, 0, 0.14f, 0.24f, 0.14f, 0.35f, 0.10f, 0.55f);
    part(e->x, e->y, e->z, yaw,  0.22f, 0.45f, 0, 0.14f, 0.24f, 0.14f, 0.35f, 0.10f, 0.55f);
    part(e->x, e->y, e->z, yaw, -0.2f, -0.38f, sw, 0.2f, 0.12f, 0.24f, 0.05f, 0.02f, 0.10f);
    part(e->x, e->y, e->z, yaw,  0.2f, -0.38f, -sw, 0.2f, 0.12f, 0.24f, 0.05f, 0.02f, 0.10f);
  } else if (e->type == 1) {
    float hop = fabsf(sinf(e->t * 5.0f)), st = 1.0f + hop * 0.25f;
    part(e->x, e->y, e->z, yaw, 0, 0.1f, 0, 0.65f / st, 0.85f * st, 0.65f / st, 0.80f, 0.20f, 0.85f);
    part(e->x, e->y, e->z, yaw, -0.16f, 0.30f, 0.33f, 0.14f, 0.14f, 0.05f, 1.0f, 0.95f, 0.2f);
    part(e->x, e->y, e->z, yaw,  0.16f, 0.30f, 0.33f, 0.14f, 0.14f, 0.05f, 1.0f, 0.95f, 0.2f);
    part(e->x, e->y, e->z, yaw, 0, 0.0f, 0.34f, 0.40f, 0.10f, 0.05f, 0.1f, 0.0f, 0.2f);
  } else {
    float pl = 0.9f + sinf(e->t * 6.0f) * 0.12f;
    DO(e->x, e->y, e->z, pl, pl * 1.3f, pl, e->t * 2.0f, 1.0f, 0.3f, 0.8f);
    for (int k = 0; k < 3; k++) {
      float a = e->t * 3.0f + k * 2.094f;
      DC(e->x + cosf(a) * 0.8f, e->y + sinf(a * 2) * 0.2f, e->z + sinf(a) * 0.8f, 0.18f, 0.18f, 0.18f, a, 1.0f, 0.85f, 0.4f);
    }
  }
}

static void drawWorld(void) {
  // ocean follows the camera, drifting slowly
  float ox = floorf(camX / OCEAN_S) * OCEAN_S + sinf(animT * 0.3f) * 3.0f;
  float oz = floorf(camZ / OCEAN_S) * OCEAN_S + cosf(animT * 0.25f) * 3.0f;
  dm(OCEAN_OFF, OCEANV, ox, OCEAN_Y, oz, 1, 1, 1, 0, 1, 1, 1);
  // tiles + coral in one batch each (rush phase lights everything warm)
  float tr = 1.0f, tg = 1.0f, tb = 1.0f;
  if (phase == P_RUSH) { float p = 0.5f + 0.5f * sinf(animT * 6.0f); tr = 1.25f; tg = 0.92f + 0.05f * p; tb = 0.72f; }
  C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, uProj, &gvp);
  C3D_FVUnifSet(GPU_VERTEX_SHADER, uTint, tr, tg, tb, 1.0f);
  C3D_DrawArrays(GPU_TRIANGLES, CELL_OFF, cellVerts);
  if (nCoral > 0) C3D_DrawArrays(GPU_TRIANGLES, CORAL_OFF, nCoral * 72);

  // beacon beam on the altar
  {
    float bx = wx(cenX), bz = wx(cenZ), bt = 0.9f;
    if (cstate[cenZ][cenX] != 3) {
      if (phase == P_RUSH || beaconOn) {
        float pl = 0.85f + sinf(animT * 5.0f) * 0.15f;
        DC(bx, bt + 20, bz, 2.4f, 40, 2.4f, animT * 0.5f, 1.0f * pl, 0.55f * pl, 0.15f * pl);
        DC(bx, bt + 20, bz, 1.5f, 40.5f, 1.5f, -animT * 0.7f, 1.0f * pl, 0.85f * pl, 0.40f * pl);
        DC(bx, bt + 20, bz, 0.8f, 41, 0.8f, animT, 1.0f, 1.0f, 0.85f);
      } else {
        DC(bx, bt + 6, bz, 0.5f, 12, 0.5f, 0, 0.55f, 0.42f, 0.16f);
      }
      DO(bx, bt + 1.0f + sinf(animT * 3.0f) * 0.15f, bz, 0.8f, 1.2f, 0.8f, animT * 2.0f, 1.0f, 0.9f, 0.5f);
    }
  }
  // exit portal
  {
    float ex = wx(exitX), ez = wx(exitZ), et = cellTop(exitX, exitZ);
    float br = (phase == P_RUSH) ? 1.0f : 0.35f;
    DC(ex - 1.1f, et + 1.2f, ez, 0.25f, 2.4f, 0.25f, 0, 0.2f * br, 1.0f * br, 0.5f * br);
    DC(ex + 1.1f, et + 1.2f, ez, 0.25f, 2.4f, 0.25f, 0, 0.2f * br, 1.0f * br, 0.5f * br);
    DC(ex, et + 2.5f, ez, 2.45f, 0.25f, 0.25f, 0, 0.2f * br, 1.0f * br, 0.5f * br);
    DO(ex, et + 1.3f, ez, 0.9f, 1.3f, 0.9f, animT * 3.0f, 0.4f * br, 1.0f * br, 0.7f * br);
  }
  // jump pads
  for (int k = 0; k < nPads; k++) {
    if (cstate[pads[k].iz][pads[k].ix] == 3) continue;
    float wxp = wx(pads[k].ix), wzp = wx(pads[k].iz), t = cellTop(pads[k].ix, pads[k].iz);
    DC(wxp, t + 0.07f, wzp, 0.9f, 0.14f, 0.9f, 0, 0.2f, 0.9f, 1.0f);
    DC(wxp, t + 0.17f, wzp, 0.45f, 0.06f, 0.45f, animT * 2.0f, 1, 1, 1);
  }
  // mines: black holes with a purple glow
  for (int k = 0; k < nm; k++) {
    if (!mines[k].alive || cstate[mines[k].iz][mines[k].ix] == 3) continue;
    float wxm = wx(mines[k].ix), wzm = wx(mines[k].iz), t = cellTop(mines[k].ix, mines[k].iz);
    float bl = 0.5f + 0.5f * sinf(animT * 4.0f + k);
    DC(wxm, t + 0.04f, wzm, 0.8f, 0.05f, 0.8f, 0, 0.45f * bl, 0.1f, 0.6f * bl);
    DC(wxm, t + 0.07f, wzm, 0.6f, 0.05f, 0.6f, 0, 0.0f, 0.0f, 0.0f);
  }
  // gifts: pink gems, golden chicks
  for (int k = 0; k < ng; k++) {
    Gift *g = &gifts[k]; if (g->got) continue;
    float top = cellTop(g->ix, g->iz); if (top < -1e8f) continue;
    float gx = wx(g->ix), gz = wx(g->iz), gy = top + 0.7f + sinf(animT * 3.0f + k) * 0.12f;
    if (g->gold) {
      float yw = animT * 2.0f + k;
      DC(gx, gy, gz, 0.55f, 0.50f, 0.55f, yw, 1.0f, 0.88f, 0.1f);
      DC(gx, gy + 0.38f, gz, 0.38f, 0.34f, 0.38f, yw, 1.0f, 0.92f, 0.2f);
      part(gx, gy, gz, yw, 0, 0.40f, 0.20f, 0.08f, 0.08f, 0.10f, 1.0f, 0.5f, 0.1f);
      part(gx, gy, gz, yw, -0.1f, 0.46f, 0.18f, 0.05f, 0.05f, 0.04f, 0.1f, 0.1f, 0.1f);
      part(gx, gy, gz, yw,  0.1f, 0.46f, 0.18f, 0.05f, 0.05f, 0.04f, 0.1f, 0.1f, 0.1f);
    } else {
      DO(gx, gy, gz, 0.50f, 0.65f, 0.50f, animT * 2.0f + k, 0.95f, 0.65f, 1.0f);
    }
  }
  for (int k = 0; k < ne; k++) drawEnemy(&en[k]);
  drawTrail();
  drawPlayer();
  for (int k = 0; k < MAXPART; k++) {
    Part *p = &parts[k]; if (p->life <= 0) continue;
    float s = p->sz * fminf(1.0f, p->life * 2.0f);
    DC(p->x, p->y, p->z, s, s, s, 0, p->r, p->g, p->b);
  }
}

// ---------- HUD (flat rectangles, tiny 3x5 font) ----------
static void rect(float x, float y, float w, float h, float r, float g, float b) {
  dm(QUAD_OFF, 6, x + w * 0.5f, y + h * 0.5f, 0.5f, w, h, 1, 0, r, g, b);
}
static const unsigned char *glyph(char c) {
  static const unsigned char G[][5] = {
    {7,5,5,5,7}, {2,6,2,2,7}, {7,1,7,4,7}, {7,1,7,1,7}, {5,5,7,1,1},
    {7,4,7,1,7}, {7,4,7,5,7}, {7,1,1,1,1}, {7,5,7,5,7}, {7,5,7,1,7},      // 0-9
    {1,1,2,4,4}, {0,0,7,0,0}, {5,5,2,5,5}, {4,4,4,4,7}, {7,4,7,4,7}, {5,5,5,5,2}, {0,0,0,0,0}  // / - X L E V space
  };
  if (c >= '0' && c <= '9') return G[c - '0'];
  switch (c) { case '/': return G[10]; case '-': return G[11]; case 'X': return G[12]; case 'L': return G[13];
               case 'E': return G[14]; case 'V': return G[15]; default: return G[16]; }
}
static float textW(const char *s, float sc) { return (float)strlen(s) * 4.0f * sc - sc; }
static void text(const char *s, float x, float y, float sc, float r, float g, float b) {
  for (; *s; s++, x += 4.0f * sc) {
    const unsigned char *gl = glyph(*s);
    for (int row = 0; row < 5; row++) {
      int c = 0;
      while (c < 3) {
        if (gl[row] & (4 >> c)) {
          int run = 1; while (c + run < 3 && (gl[row] & (4 >> (c + run)))) run++;
          rect(x + c * sc, y + row * sc, run * sc, sc, r, g, b);
          c += run;
        } else c++;
      }
    }
  }
}
static void drawHUD(void) {
  if (state != S_PLAY) return;
  C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
  Mtx_OrthoTilt(&gvp, 0.0f, 400.0f, 240.0f, 0.0f, 0.0f, 1.0f, true);
  char buf[32];
  // progress bar (gifts while gathering, remaining collapse time while rushing)
  float frac = (phase == P_COLLECT) ? (ngReg ? (float)giftsGot / ngReg : 0) : fmaxf(0.0f, 1.0f - rushT / rushMax);
  rect(110, 8, 180, 10, 0.06f, 0.05f, 0.30f);
  rect(110, 8, 180 * frac, 10, 0.78f, 0.62f, 0.98f);
  // counter, bottom centre
  snprintf(buf, sizeof buf, "%d / %d", giftsGot, ngReg);
  text(buf, 200 - textW(buf, 3) * 0.5f, 208, 3, 0.95f, 0.95f, 0.95f);
  // golden gifts, top right
  snprintf(buf, sizeof buf, "X %d", goldGot);
  text(buf, 345, 22, 2, 1.0f, 0.85f, 0.2f);
  // level title
  if (titleT > 0) {
    float f = fminf(1.0f, titleT);
    snprintf(buf, sizeof buf, "LEVEL %d", level);
    text(buf, 200 - textW(buf, 7) * 0.5f, 80, 7, 0.9f * f, 0.92f * f, 0.95f * f);
  }
  C3D_DepthTest(true, GPU_GREATER, GPU_WRITE_ALL);
}

static void renderEye(C3D_RenderTarget *t, float side, float iod) {
  C3D_RenderTargetClear(t, C3D_CLEAR_ALL, 0x07161FFF, 0);
  C3D_FrameDrawOn(t);
  C3D_Mtx proj, view;
  Mtx_PerspStereoTilt(&proj, C3D_AngleFromDegrees(52.0f), C3D_AspectRatioTop, 0.2f, 400.0f, side * iod, 10.0f, false);
  float dist = 8.0f, hgt = 4.6f;
  float ex = camX + sinf(cyaw) * dist, ey = camY + hgt, ez = camZ + cosf(cyaw) * dist;
  Mtx_LookAt(&view, FVec3_New(ex, ey, ez), FVec3_New(camX, camY + 0.5f, camZ), FVec3_New(0, 1, 0), false);
  Mtx_Multiply(&gvp, &proj, &view);
  drawWorld();
  drawHUD();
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
    case S_PLAY:
      printf("\n  Level %d   %s\n  Gifts %d/%d   Golden: %d   Wallet: %d\n\n", level, clsName[cls], giftsGot, ngReg, goldGot, wallet);
      if (phase == P_COLLECT && !beaconOn) printf("  Collect every gift!\n");
      else if (phase == P_COLLECT) printf("  Reach the BEACON (gold altar)!\n");
      else printf("  RUSH! Grab gold, reach the green EXIT!\n");
      printf("\n  B jump  A dash  L/R camera\n");
      break;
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
  // static meshes: unit cube, unit octahedron, unit quad, ocean
  vc = CUBE_OFF; { float w[3] = { 1, 1, 1 }; emitBox(0, 0, 0, 0.5f, 0.5f, 0.5f, w, w); }
  vc = OCT_OFF; emitOcta(0, 0, 0, 1, 1, 1, 1, 1, 1);
  vc = QUAD_OFF; { float q[4][3] = { {-.5f,-.5f,0}, {.5f,-.5f,0}, {.5f,.5f,0}, {-.5f,.5f,0} }; quad4(q, 1, 1, 1); }
  bakeOcean();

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

    float kx = 1.0f - expf(-dt * 8.0f), ky = 1.0f - expf(-dt * 4.0f);
    camX += (px - camX) * kx; camZ += (pz - camZ) * kx; camY += ((py + 1.0f) - camY) * ky;

    if (state == S_PLAY && ++frame % 15 == 0) dirty = 1;
    if (dirty) { drawBottom(); dirty = 0; }

    float slider = osGet3DSliderState();
    int stereo = slider > 0.02f;
    if (stereo != lastStereo) { gfxSet3D(stereo); lastStereo = stereo; }
    float iod = slider * 0.4f;

    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    // the GPU is idle here, so it is safe to rewrite vertex data
    if (needBake) bakeAll(); else rebakeMoving();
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
