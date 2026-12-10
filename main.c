// Nullscape 3DS - tile-corridor edition (citro3d + ndsp).
// Checkered corridors over a dark ocean. Collect gifts -> reach the light Beacon on the altar
// -> Rush: tiles crumble toward the Exit while Golden Gifts appear.
// Controls: Circle Pad/D-pad move, B jump, A dash, L/R camera, SELECT music, Start quit.
// Top screen = game (3D slider for stereoscopic 3D). Bottom screen = minimap and status.
// All sound is synthesized in code (needs dspfirm.cdc on the SD card, otherwise silent).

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
#define MINI_MAX 2400
#define UIT_MAX 6000
#define UID_MAX 3000
#define UIB_MAX 16000
#define CUBE_OFF 0
#define OCT_OFF 36
#define QUAD_OFF 60
#define OCEAN_OFF 66
#define CORAL_OFF (OCEAN_OFF + OCEANV)
#define CELL_OFF (CORAL_OFF + CORALV)
#define MINI_OFF (CELL_OFF + CELLV_MAX)
#define UIT_OFF (MINI_OFF + MINI_MAX * 6)
#define UID_OFF (UIT_OFF + UIT_MAX)
#define UIB_OFF (UID_OFF + UID_MAX)
#define VBO_VERTS (UIB_OFF + UIB_MAX)
#define RND(n) (rand() % (n))

enum { S_TITLE, S_PLAY, S_VOTE, S_SHOP, S_OVER };
enum { P_COLLECT, P_RUSH };
enum { C_NONE, C_FLOOR, C_BLOCK, C_ALTAR, C_EXIT };
enum { SFX_JUMP, SFX_AIRJUMP, SFX_DASH, SFX_GIFT, SFX_GOLD, SFX_HURT, SFX_DIE, SFX_PAD, SFX_READY,
       SFX_RUSH, SFX_CRUMBLE, SFX_WIN, SFX_CLICK, SFX_SELECT, SFX_COIN, SFX_ERR, SFX_LAND, NSFX };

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
static unsigned char ctype[GH][GW], cstate[GH][GW], cedge[GH][GW], cdirty[GH][GW], cms[GH][GW];
static float cdrop[GH][GW], cvel[GH][GW], cfall[GH][GW], ctimer[GH][GW];
static int cvs[GH][GW], cvn[GH][GW], dcen[GH][GW], dex[GH][GW], cmini[GH][GW];
static int cellVerts, exitX, exitZ, cenX = GW / 2, cenZ = GH / 2;
static int needBake = 1, miniFlush = 0, nMini;
static int minX, minZ; static float mox, moy, ms;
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
static float coyote, jumpBuf, dashT, dashCd, dashCdMax = 1.0f, stun;
static int airLeft, shield, cls;

// ---------- run state ----------
static int level, state, phase, goldGot, wallet, beaconOn, dirty = 1, lives, bestLevel, totalGifts;
static float rushT, rushMax, animT, titleT, cyaw, camX, camY, camZ, shakeT, crumbleCd, botTimer, msgT;
static int extraChasers, springers, orbs, airMax;
static float enemySpd = 1.0f, spdMul = 1.0f, collapseMul = 1.0f, dashCdBase = 0;
static int vopt[3], vsel, shopSel, musicOn = 1;
static const char *msgText = "";

static const char *clsName[2] = { "DIVER", "CHARGER" };
static const char *voteName[6] = {
  "ENEMY: CHASER +1", "ENEMY: SPRINGER +1", "ENEMY: HOMING ORB +1",
  "CURSE: ENEMIES FASTER", "CURSE: YOU ARE SLOWER", "CURSE: FASTER COLLAPSE"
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

// =====================================================================
//  AUDIO (ndsp, everything synthesized)
// =====================================================================
#define SR 22050
static int audioOk;
static float sinT[1024];
static s16 *sfxBuf[NSFX]; static int sfxLen[NSFX]; static ndspWaveBuf sfxWB[NSFX];
static s16 *musBuf[2]; static int musLen[2]; static ndspWaveBuf musWB[2];
static float musVol[2];
static const float sfxVol[NSFX] = { 0.50f, 0.50f, 0.45f, 0.55f, 0.55f, 0.65f, 0.75f, 0.50f, 0.60f,
                                    0.75f, 0.40f, 0.65f, 0.35f, 0.50f, 0.50f, 0.40f, 0.30f };

static float lsin(float c) { c -= floorf(c); return sinT[(int)(c * 1024.0f) & 1023]; }
static float ltri(float c) { c -= floorf(c); return 4.0f * fabsf(c - 0.5f) - 1.0f; }
static float lsq(float c) { c -= floorf(c); return c < 0.5f ? 0.6f : -0.6f; }
static float wave(int w, float c) { return w == 0 ? lsin(c) : (w == 1 ? lsq(c) : ltri(c)); }
static s16 clip16(float x) { if (x > 1) x = 1; if (x < -1) x = -1; return (s16)(x * 28000.0f); }
static s16 *newBuf(float dur, int *n) {
  *n = (int)(dur * SR);
  s16 *b = (s16 *)linearAlloc((size_t)*n * 2);
  if (b) memset(b, 0, (size_t)*n * 2);
  return b;
}
static void mkSweep(int id, float f0, float f1, float dur, int w, float noise) {
  int n; s16 *b = newBuf(dur, &n); if (!b) return; float ph = 0;
  for (int i = 0; i < n; i++) {
    float t = (float)i / SR, k = t / dur, f = f0 + (f1 - f0) * k, e = (1 - k) * (1 - k);
    if (t < 0.004f) e *= t / 0.004f;
    ph += f / SR;
    float s = wave(w, ph) * (1 - noise) + (frand() * 2 - 1) * noise;
    b[i] = clip16(s * e * 0.8f);
  }
  sfxBuf[id] = b; sfxLen[id] = n;
}
static void mkSeq(int id, const float *f, int cnt, float nd, int w) {
  int n; s16 *b = newBuf(nd * cnt + 0.05f, &n); if (!b) return;
  int per = (int)(nd * SR);
  for (int i = 0; i < cnt * per && i < n; i++) {
    int k = i / per; float t = (float)(i % per) / per, e = (1 - t) * (1 - t);
    if (t < 0.05f) e *= t / 0.05f;
    b[i] = clip16(wave(w, f[k] * (float)i / SR) * e * 0.8f);
  }
  sfxBuf[id] = b; sfxLen[id] = n;
}
static void mkMusic(int slot, int intense) {
  static const float CH[4][4] = {
    { 220.0f, 261.6f, 329.6f, 440.0f }, { 174.6f, 220.0f, 261.6f, 349.2f },
    { 261.6f, 329.6f, 392.0f, 523.3f }, { 196.0f, 246.9f, 293.7f, 392.0f } };
  static const int PAT[8] = { 0, 1, 2, 3, 2, 1, 2, 1 };
  float barDur = intense ? 1.6f : 2.0f;
  int barN = (int)(barDur * SR), n = barN * 4, stepN = barN / (intense ? 16 : 8), beatN = barN / 4;
  s16 *b = (s16 *)linearAlloc((size_t)n * 2); if (!b) return;
  for (int i = 0; i < n; i++) {
    int bar = i / barN, j = i % barN, step = j / stepN, bt = j % beatN;
    float T = (float)i / SR, root = CH[bar][0];
    float se = 1.0f - (float)(j % stepN) / stepN; se *= se;
    int jm = j % stepN; if (jm < 80) se *= (float)jm / 80.0f;
    float arp = (lsin(CH[bar][PAT[step & 7]] * T) * 0.6f + ltri(CH[bar][PAT[step & 7]] * 2.0f * T) * 0.25f) * se * 0.30f;
    float pad = lsin(root * 0.5f * T) * sinf(PI * (float)j / barN) * 0.16f + lsin(CH[bar][2] * 0.5f * T) * sinf(PI * (float)j / barN) * 0.08f;
    float be = 1.0f - (float)bt / beatN; be *= be;
    float bass = 0;
    if (intense || ((j / beatN) & 1) == 0) bass = ltri(root * 0.5f * T) * be * (intense ? 0.28f : 0.20f);
    float hat = 0;
    if (intense && (step & 1)) hat = (frand() * 2 - 1) * 0.05f * se;
    b[i] = clip16(arp + pad + bass + hat);
  }
  musBuf[slot] = b; musLen[slot] = n;
}
static void chSetup(int ch, float vol) {
  ndspChnReset(ch); ndspChnSetInterp(ch, NDSP_INTERP_LINEAR); ndspChnSetRate(ch, (float)SR);
  ndspChnSetFormat(ch, NDSP_FORMAT_MONO_PCM16);
  float mix[12]; memset(mix, 0, sizeof mix); mix[0] = vol; mix[1] = vol; ndspChnSetMix(ch, mix);
}
static void audioInit(void) {
  if (R_FAILED(ndspInit())) return;
  ndspSetOutputMode(NDSP_OUTPUT_STEREO);
  for (int i = 0; i < 1024; i++) sinT[i] = sinf(2.0f * PI * i / 1024.0f);
  mkSweep(SFX_JUMP, 280, 620, 0.14f, 0, 0);
  mkSweep(SFX_AIRJUMP, 520, 1000, 0.14f, 2, 0);
  mkSweep(SFX_DASH, 900, 250, 0.22f, 0, 0.7f);
  { static const float f[] = { 988, 1319 }; mkSeq(SFX_GIFT, f, 2, 0.09f, 0); }
  { static const float f[] = { 1047, 1319, 1568, 2093 }; mkSeq(SFX_GOLD, f, 4, 0.07f, 2); }
  mkSweep(SFX_HURT, 600, 120, 0.25f, 1, 0.3f);
  mkSweep(SFX_DIE, 500, 60, 0.6f, 1, 0.2f);
  mkSweep(SFX_PAD, 180, 900, 0.25f, 0, 0);
  { static const float f[] = { 523, 659, 784, 1047, 1319 }; mkSeq(SFX_READY, f, 5, 0.10f, 2); }
  mkSweep(SFX_RUSH, 100, 900, 0.9f, 2, 0.25f);
  mkSweep(SFX_CRUMBLE, 140, 60, 0.3f, 0, 0.9f);
  { static const float f[] = { 523, 659, 784, 1047, 784, 1047, 1319 }; mkSeq(SFX_WIN, f, 7, 0.10f, 0); }
  mkSweep(SFX_CLICK, 800, 700, 0.04f, 1, 0);
  { static const float f[] = { 660, 990 }; mkSeq(SFX_SELECT, f, 2, 0.06f, 1); }
  { static const float f[] = { 1319, 1760 }; mkSeq(SFX_COIN, f, 2, 0.07f, 1); }
  mkSweep(SFX_ERR, 200, 150, 0.15f, 1, 0);
  mkSweep(SFX_LAND, 140, 60, 0.08f, 0, 0.4f);
  mkMusic(0, 0); mkMusic(1, 1);
  for (int i = 0; i < NSFX; i++) {
    chSetup(1 + i, sfxVol[i]);
    if (sfxBuf[i]) DSP_FlushDataCache(sfxBuf[i], (u32)sfxLen[i] * 2);
  }
  for (int m = 0; m < 2; m++) {
    chSetup(18 + m, 0.0f);
    if (musBuf[m]) {
      DSP_FlushDataCache(musBuf[m], (u32)musLen[m] * 2);
      memset(&musWB[m], 0, sizeof(ndspWaveBuf));
      musWB[m].data_vaddr = musBuf[m]; musWB[m].nsamples = musLen[m]; musWB[m].looping = true;
      ndspChnWaveBufAdd(18 + m, &musWB[m]);
    }
  }
  audioOk = 1;
}
static void sfx(int id) {
  if (!audioOk || !sfxBuf[id]) return;
  int ch = 1 + id;
  ndspChnWaveBufClear(ch);
  memset(&sfxWB[id], 0, sizeof(ndspWaveBuf));
  sfxWB[id].data_vaddr = sfxBuf[id]; sfxWB[id].nsamples = sfxLen[id]; sfxWB[id].looping = false;
  ndspChnWaveBufAdd(ch, &sfxWB[id]);
}
static void audioUpdate(void) {
  if (!audioOk) return;
  float tc = 0, ti = 0;
  if (musicOn) {
    if (state == S_PLAY && phase == P_RUSH) ti = 0.40f;
    else tc = (state == S_PLAY) ? 0.35f : 0.22f;
  }
  float tg[2] = { tc, ti };
  for (int m = 0; m < 2; m++) {
    float d = tg[m] - musVol[m];
    if (fabsf(d) > 0.002f) {
      musVol[m] += d * 0.06f;
      float mix[12]; memset(mix, 0, sizeof mix); mix[0] = musVol[m]; mix[1] = musVol[m];
      ndspChnSetMix(18 + m, mix);
    }
  }
}

// =====================================================================
//  MESH EMIT
// =====================================================================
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
static void bakeMini(int x, int z, int mode) {
  int id = cmini[z][x]; if (id < 0) return;
  vc = MINI_OFF + id * 6;
  if (mode == 2) { for (int k = 0; k < 6; k++) vtx(0, -100, 0.5f, 0, 0, 0); return; }
  float r = 0.17f + (((x + z) & 1) ? 0.03f : 0), g = 0.24f + (((x + z) & 1) ? 0.03f : 0), b = 0.32f;
  int t = ctype[z][x];
  if (t == C_ALTAR) { r = 1.0f; g = 0.85f; b = 0.4f; }
  else if (t == C_EXIT) { r = 0.3f; g = 0.9f; b = 0.5f; }
  else if (t == C_BLOCK) { r = 0.3f; g = 0.6f; b = 0.55f; }
  else if (cedge[z][x] & 16) { r = 0.12f; g = 0.38f; b = 0.38f; }
  if (mode == 1) { r = 1.0f; g = 0.5f; b = 0.15f; }
  float px0 = mox + (x - minX) * ms, py0 = moy + (z - minZ) * ms, w = ms + 0.4f;
  float q[4][3] = { {px0,py0,0.5f}, {px0+w,py0,0.5f}, {px0+w,py0+w,0.5f}, {px0,py0+w,0.5f} };
  quad4(q, r, g, b);
}

// =====================================================================
//  LEVEL GENERATION
// =====================================================================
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
  memset(cdrop, 0, sizeof cdrop); memset(cvel, 0, sizeof cvel); memset(ctimer, 0, sizeof ctimer); memset(cms, 0, sizeof cms);
  stamp(cenX, cenZ, 4);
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
  int best = -1; exitX = cenX; exitZ = cenZ;
  for (int z = 2; z < GH - 2; z++) for (int x = 2; x < GW - 2; x++)
    if (ctype[z][x] == C_FLOOR && innerCell(x, z) && dcen[z][x] > best) { best = dcen[z][x]; exitX = x; exitZ = z; }
  for (int dz = -1; dz <= 1; dz++) for (int dx = -1; dx <= 1; dx++) ctype[exitZ + dz][exitX + dx] = C_EXIT;
  for (int dz = -1; dz <= 1; dz++) for (int dx = -1; dx <= 1; dx++) ctype[cenZ + dz][cenX + dx] = C_ALTAR;
  bfs(exitX, exitZ, dex);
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
  cellVerts = 0; nMini = 0; minX = GW; minZ = GH; int maxX = 0, maxZ = 0;
  for (int z = 0; z < GH; z++) for (int x = 0; x < GW; x++) {
    cedge[z][x] = 0; cvs[z][x] = 0; cvn[z][x] = 0; cmini[z][x] = -1;
    int t = ctype[z][x]; if (t == C_NONE) continue;
    int rim = 0;
    for (int d = 0; d < 4; d++) {
      int nx = x + DX4[d], nz = z + DZ4[d];
      int nt = inGrid(nx, nz) ? ctype[nz][nx] : C_NONE;
      int bit = (d == 0) ? 2 : (d == 1) ? 8 : (d == 2) ? 1 : 4;
      if (nt == C_NONE) { cedge[z][x] |= bit; rim = 1; }
      else if (baseTop(nt) < baseTop(t) - 0.01f) cedge[z][x] |= bit;
    }
    if (rim) cedge[z][x] |= 16;
    int sides = ((cedge[z][x] & 1) ? 1 : 0) + ((cedge[z][x] & 2) ? 1 : 0) + ((cedge[z][x] & 4) ? 1 : 0) + ((cedge[z][x] & 8) ? 1 : 0);
    int n = 6 + 6 * sides;
    if (cellVerts + n > CELLV_MAX) { ctype[z][x] = C_NONE; cedge[z][x] = 0; continue; }
    cvs[z][x] = CELL_OFF + cellVerts; cvn[z][x] = n; cellVerts += n;
    if (nMini < MINI_MAX) cmini[z][x] = nMini++;
    if (x < minX) minX = x; if (x > maxX) maxX = x; if (z < minZ) minZ = z; if (z > maxZ) maxZ = z;
  }
  { float w = (float)(maxX - minX + 1), h = (float)(maxZ - minZ + 1);
    ms = fminf(144.0f / w, 144.0f / h);
    mox = 10.0f + (144.0f - w * ms) * 0.5f; moy = 34.0f + (144.0f - h * ms) * 0.5f; }
  nCoral = 0;
  for (int tries = 0; tries < 800 && nCoral < MAXCORAL; tries++) {
    int x = 1 + RND(GW - 2), z = 1 + RND(GH - 2);
    if (ctype[z][x] != C_FLOOR || !(cedge[z][x] & 16)) continue;
    int d = RND(4), nx = x + DX4[d], nz = z + DZ4[d];
    if (ctype[nz][nx] != C_NONE) continue;
    coral[nCoral][0] = wx(x) + DX4[d] * CELL * 0.8f; coral[nCoral][1] = -0.6f; coral[nCoral][2] = wx(z) + DZ4[d] * CELL * 0.8f; nCoral++;
  }
  // gifts (balanced: fewer, so a level takes about a minute)
  ngReg = 10 + level * 2; if (ngReg > 38) ngReg = 38; ng = ngReg; giftsGot = 0;
  for (int i = 0; i < ng; i++) { randCell(3, 999, &gifts[i].ix, &gifts[i].iz); gifts[i].got = 0; gifts[i].gold = 0; }
  nm = 5 + level; if (nm > 30) nm = 30;
  for (int i = 0; i < nm; i++) { randCell(5, 999, &mines[i].ix, &mines[i].iz); mines[i].alive = 1; }
  nPads = 3;
  for (int i = 0; i < nPads; i++) { randCell(4, 999, &pads[i].ix, &pads[i].iz); pads[i].alive = 1; }
  int sx, sz; randCell(6, 14, &sx, &sz);
  px = wx(sx); pz = wx(sz); py = 0; vx = vy = vz = 0; pyaw = 0; grounded = 1; gcx = sx; gcz = sz;
  coyote = jumpBuf = dashT = dashCd = stun = 0; airLeft = airMax; shield = (cls == 1);
  phase = P_COLLECT; goldGot = 0; rushT = 0; beaconOn = 0; trailN = 0; titleT = 3.0f; shakeT = 0; crumbleCd = 0;
  ne = 0;
  int total = 1 + extraChasers + springers + orbs; if (total > MAXE) total = MAXE;
  for (int i = 0; i < total; i++) {
    Enemy *e = &en[ne++]; memset(e, 0, sizeof *e);
    e->type = (i < 1 + extraChasers) ? 0 : (i < 1 + extraChasers + springers ? 1 : 2);
    if (e->type == 2) { float a = frand() * 2 * PI; e->x = px + cosf(a) * 14; e->z = pz + sinf(a) * 14; e->y = 5; }
    else { int ex, ez; randCell(8, 999, &ex, &ez); e->x = wx(ex); e->z = wx(ez); e->y = 0.4f; e->t = frand() * 6; e->dx = 1; }
  }
  memset(parts, 0, sizeof parts);
  needBake = 1;
  camX = px; camY = py + 1; camZ = pz; cyaw = 0.6f;
  dirty = 1;
}

static void bakeAll(void) {
  bakeCoral();
  for (int z = 0; z < GH; z++) for (int x = 0; x < GW; x++) if (ctype[z][x] != C_NONE) { bakeCell(x, z, 0, 0, 0); bakeMini(x, z, 0); }
  GSPGPU_FlushDataCache(vbo, VBO_VERTS * sizeof(Vtx));
  needBake = 0; miniFlush = 0;
}
static void rebakeMoving(void) {
  int any = 0;
  for (int z = 0; z < GH; z++) for (int x = 0; x < GW; x++) {
    if (!cdirty[z][x]) continue;
    cdirty[z][x] = 0; any = 1;
    int s = cstate[z][x];
    if (s == 3) bakeCell(x, z, 0, -500.0f, 0);
    else bakeCell(x, z, (s == 1) ? sinf(animT * 70.0f + x + z) * 0.06f : 0.0f, cdrop[z][x], s == 1);
    int m = (s == 3) ? 2 : (s >= 1 ? 1 : 0);
    if (m != cms[z][x]) { cms[z][x] = (unsigned char)m; bakeMini(x, z, m); miniFlush = 1; }
  }
  if (any) GSPGPU_FlushDataCache(&vbo[CELL_OFF], cellVerts * sizeof(Vtx));
  if (miniFlush) { GSPGPU_FlushDataCache(&vbo[MINI_OFF], nMini * 6 * sizeof(Vtx)); miniFlush = 0; }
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
    case 4: spdMul -= 0.06f; if (spdMul < 0.6f) spdMul = 0.6f; break;
    case 5: collapseMul *= 0.90f; break;
  }
}
static void nextStage(void) {
  if (level == 1 || level % 2 == 0) startVote();
  else { newLevel(); state = S_PLAY; }
  dirty = 1;
}
static void finishLevel(void) {
  wallet += goldGot;
  if (level > bestLevel) bestLevel = level;
  sfx(SFX_WIN);
  int L = level; level++;
  if (L == 3 || L == 5 || L == 8 || L % 10 == 0) { shopSel = 0; state = S_SHOP; dirty = 1; }
  else nextStage();
}
static void resetRun(void) {
  level = 1; wallet = 0; extraChasers = springers = orbs = 0; airMax = 0; lives = 3; totalGifts = 0;
  enemySpd = 1.0f; spdMul = 1.0f; collapseMul = 1.0f; dashCdBase = 0;
  nextStage();
}
static void die(void) {
  sfx(SFX_DIE);
  spawnParts(px, py + 0.5f, pz, 20, 1.0f, 0.3f, 0.3f, 5.0f);
  if (lives > 1) { lives--; newLevel(); msgText = "LIFE LOST - TRY AGAIN"; msgT = 2.5f; }
  else { state = S_OVER; if (level > bestLevel) bestLevel = level; }
  dirty = 1;
}

static void startRush(void) {
  phase = P_RUSH; beaconOn = 0; rushT = 0; shakeT = 0.7f;
  sfx(SFX_RUSH);
  int maxD = 1;
  for (int z = 0; z < GH; z++) for (int x = 0; x < GW; x++) if (ctype[z][x] != C_NONE && dex[z][x] > maxD) maxD = dex[z][x];
  float k = fmaxf(0.14f, 0.23f - level * 0.006f) * collapseMul;
  for (int z = 0; z < GH; z++) for (int x = 0; x < GW; x++) {
    if (ctype[z][x] == C_NONE) continue;
    if (ctype[z][x] == C_EXIT) cfall[z][x] = -1.0f;
    else cfall[z][x] = 4.0f + (maxD - dex[z][x]) * k + hash2(x, z) * 0.5f;
  }
  rushMax = 4.5f + maxD * k;
  int golds = 6 + level / 3; if (golds > 12) golds = 12;
  for (int i = ng; i < ng + golds && i < MAXG; i++) {
    randCell(2, 999, &gifts[i].ix, &gifts[i].iz); gifts[i].got = 0; gifts[i].gold = 1;
  }
  ng += golds; if (ng > MAXG) ng = MAXG;
  spawnParts(wx(cenX), 1.0f, wx(cenZ), 30, 1.0f, 0.85f, 0.4f, 6.0f);
  msgText = "RUSH! REACH THE EXIT"; msgT = 2.5f;
  dirty = 1;
}
static void updateCollapse(float dt) {
  rushT += dt; if (crumbleCd > 0) crumbleCd -= dt;
  int hit = 0;
  for (int z = 0; z < GH; z++) for (int x = 0; x < GW; x++) {
    if (ctype[z][x] == C_NONE) continue;
    int s = cstate[z][x];
    if (s == 0) { if (cfall[z][x] >= 0 && rushT >= cfall[z][x]) { cstate[z][x] = 1; ctimer[z][x] = 0.55f; cdirty[z][x] = 1; hit = 1; } }
    else if (s == 1) { ctimer[z][x] -= dt; cdirty[z][x] = 1; if (ctimer[z][x] <= 0) { cstate[z][x] = 2; cvel[z][x] = 0; if (RND(8) == 0) spawnParts(wx(x), 0.0f, wx(z), 2, 0.2f, 0.5f, 0.5f, 2.0f); } }
    else if (s == 2) {
      cvel[z][x] += 32.0f * dt; cdrop[z][x] -= cvel[z][x] * dt; cdirty[z][x] = 1;
      if (cdrop[z][x] < -40.0f) cstate[z][x] = 3;
    }
  }
  if (hit && crumbleCd <= 0) { sfx(SFX_CRUMBLE); crumbleCd = 0.2f; }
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
  if (msgT > 0) msgT -= dt;
  if (shakeT > 0) shakeT -= dt;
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
    dashCdMax = fmaxf(0.25f, ((cls == 0) ? 0.7f : 1.1f) - dashCdBase); dashCd = dashCdMax;
    if (cls == 0) vy = 0.5f;
    sfx(SFX_DASH);
    spawnParts(px, py + 0.4f, pz, 6, 0.8f, 0.95f, 1.0f, 2.0f);
  }
  if (kDown & KEY_B) jumpBuf = 0.12f;
  if (jumpBuf > 0) jumpBuf -= dt;
  if (grounded) { coyote = 0.10f; airLeft = airMax; } else if (coyote > 0) coyote -= dt;
  if (jumpBuf > 0 && stun <= 0) {
    if (coyote > 0) { vy = 10.5f; coyote = 0; jumpBuf = 0; grounded = 0; sfx(SFX_JUMP); spawnParts(px, py, pz, 4, 1, 1, 1, 1.5f); }
    else if (airLeft > 0) { vy = 9.5f; airLeft--; jumpBuf = 0; sfx(SFX_AIRJUMP); spawnParts(px, py + 0.2f, pz, 8, 0.7f, 1, 0.8f, 2.5f); }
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
  if (grounded && cstate[gcz][gcx] == 2) py = cellTop(gcx, gcz);
  { int wasG = grounded; float pvy = vy; movePlayer(dt); if (grounded && !wasG && pvy < -8.0f) sfx(SFX_LAND); }

  if (dashT > 0 || hypotf(vx, vz) > 5.0f) {
    for (int i = 17; i > 0; i--) { trail[i][0] = trail[i - 1][0]; trail[i][1] = trail[i - 1][1]; trail[i][2] = trail[i - 1][2]; }
    trail[0][0] = px; trail[0][1] = py; trail[0][2] = pz; if (trailN < 18) trailN++;
  } else if (trailN > 0) trailN--;

  if (grounded) {
    for (int i = 0; i < nPads; i++) {
      if (cstate[pads[i].iz][pads[i].ix] == 3) continue;
      float wxp = wx(pads[i].ix), wzp = wx(pads[i].iz);
      if (hypotf(px - wxp, pz - wzp) < 0.6f) { vy = 16.0f; grounded = 0; coyote = 0; sfx(SFX_PAD); spawnParts(wxp, py, wzp, 10, 0.2f, 0.9f, 1.0f, 3.0f); }
    }
  }
  for (int i = 0; i < nm; i++) {
    if (!mines[i].alive || cstate[mines[i].iz][mines[i].ix] == 3) continue;
    float wxm = wx(mines[i].ix), wzm = wx(mines[i].iz), top = cellTop(mines[i].ix, mines[i].iz);
    if (hypotf(px - wxm, pz - wzm) < 0.5f && fabsf(py - top) < 0.6f) {
      if (shield) {
        shield = 0; stun = 0.7f; mines[i].alive = 0; vy = 7.0f; vx = (px - wxm) * 8; vz = (pz - wzm) * 8;
        sfx(SFX_HURT); spawnParts(wxm, top + 0.3f, wzm, 16, 0.8f, 0.3f, 1.0f, 4.0f); dirty = 1;
      } else { die(); return; }
    }
  }
  int prevGot = giftsGot; giftsGot = 0;
  for (int i = 0; i < ng; i++) {
    Gift *g = &gifts[i];
    if (g->got) { if (!g->gold) giftsGot++; continue; }
    float top = cellTop(g->ix, g->iz);
    if (top < -1e8f) { g->got = 1; continue; }
    float gx = wx(g->ix), gz = wx(g->iz), gy = top + 0.8f;
    if (hypotf(px - gx, pz - gz) < 0.85f && fabsf(py + 0.45f - gy) < 1.0f) {
      g->got = 1; if (g->gold) { goldGot++; sfx(SFX_GOLD); } else { giftsGot++; sfx(SFX_GIFT); totalGifts++; }
      spawnParts(gx, gy, gz, 10, g->gold ? 1.0f : 0.9f, g->gold ? 0.85f : 0.8f, g->gold ? 0.1f : 1.0f, 3.5f);
      dirty = 1;
    }
  }
  (void)prevGot;
  if (phase == P_COLLECT && giftsGot >= ngReg && !beaconOn) { beaconOn = 1; sfx(SFX_READY); msgText = "BEACON READY - GO TO THE ALTAR"; msgT = 3.0f; dirty = 1; }
  if (phase == P_COLLECT && beaconOn) {
    if (hypotf(px - wx(cenX), pz - wx(cenZ)) < 1.5f && fabsf(py - 0.9f) < 0.8f) startRush();
  }
  if (phase == P_RUSH) {
    updateCollapse(dt);
    if (hypotf(px - wx(exitX), pz - wx(exitZ)) < 1.5f && fabsf(py - cellTop(exitX, exitZ)) < 1.5f) { finishLevel(); return; }
    if (((int)(animT * 30)) % 4 == 0) spawnParts(wx(cenX) + (frand() - 0.5f), 1.0f, wx(cenZ) + (frand() - 0.5f), 1, 1.0f, 0.8f, 0.3f, 1.0f);
  }

  float eS = enemySpd * (1.0f + fminf((float)level, 15.0f) * 0.03f);
  for (int i = 0; i < ne; i++) {
    Enemy *e = &en[i];
    if (e->type == 2) {
      float dx = px - e->x, dy = (py + 0.5f) - e->y, dz = pz - e->z;
      float d = sqrtf(dx * dx + dy * dy + dz * dz); if (d < 0.01f) d = 0.01f;
      float sp = (1.7f + 0.4f * eS) * (d < 30 ? 1.0f : 0.3f);
      e->x += dx / d * sp * dt; e->y += dy / d * sp * dt; e->z += dz / d * sp * dt; e->t += dt;
      if (d < 0.8f) { die(); return; }
      continue;
    }
    int cx = gi(e->x), cz = gi(e->z);
    float top = cellTop(cx, cz);
    if (top < -1e8f) { e->y -= 12.0f * dt; continue; }
    float dx = px - e->x, dz = pz - e->z, d = hypotf(dx, dz);
    float sp = ((e->type == 0) ? 2.3f : 1.6f) * eS;
    int chase = (d < 9.0f && fabsf(py - top) < 2.5f);
    if (chase) {
      e->dx = dx / (d + 0.001f); e->dz = dz / (d + 0.001f);
      if (e->type == 1 && d < 3.5f) sp = 4.4f * eS;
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

// =====================================================================
//  3D DRAWING
// =====================================================================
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
  part(px, py, pz, pyaw, 0, 0.30f + bob, -0.26f, 0.16f, 0.16f, 0.14f, 1, 1, 1);
  if (shield) part(px, py, pz, pyaw, 0, 0.55f, 0, 0.75f, 0.9f, 0.75f, 0.35f, 0.65f, 1.0f);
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
  float ox = floorf(camX / OCEAN_S) * OCEAN_S + sinf(animT * 0.3f) * 3.0f;
  float oz = floorf(camZ / OCEAN_S) * OCEAN_S + cosf(animT * 0.25f) * 3.0f;
  dm(OCEAN_OFF, OCEANV, ox, OCEAN_Y, oz, 1, 1, 1, 0, 1, 1, 1);
  float tr = 1.0f, tg = 1.0f, tb = 1.0f;
  if (phase == P_RUSH) { float p = 0.5f + 0.5f * sinf(animT * 6.0f); tr = 1.25f; tg = 0.92f + 0.05f * p; tb = 0.72f; }
  C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, uProj, &gvp);
  C3D_FVUnifSet(GPU_VERTEX_SHADER, uTint, tr, tg, tb, 1.0f);
  C3D_DrawArrays(GPU_TRIANGLES, CELL_OFF, cellVerts);
  if (nCoral > 0) C3D_DrawArrays(GPU_TRIANGLES, CORAL_OFF, nCoral * 72);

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
  {
    float ex = wx(exitX), ez = wx(exitZ), et = cellTop(exitX, exitZ);
    float br = (phase == P_RUSH) ? 1.0f : 0.35f;
    DC(ex - 1.1f, et + 1.2f, ez, 0.25f, 2.4f, 0.25f, 0, 0.2f * br, 1.0f * br, 0.5f * br);
    DC(ex + 1.1f, et + 1.2f, ez, 0.25f, 2.4f, 0.25f, 0, 0.2f * br, 1.0f * br, 0.5f * br);
    DC(ex, et + 2.5f, ez, 2.45f, 0.25f, 0.25f, 0, 0.2f * br, 1.0f * br, 0.5f * br);
    DO(ex, et + 1.3f, ez, 0.9f, 1.3f, 0.9f, animT * 3.0f, 0.4f * br, 1.0f * br, 0.7f * br);
  }
  for (int k = 0; k < nPads; k++) {
    if (cstate[pads[k].iz][pads[k].ix] == 3) continue;
    float wxp = wx(pads[k].ix), wzp = wx(pads[k].iz), t = cellTop(pads[k].ix, pads[k].iz);
    DC(wxp, t + 0.07f, wzp, 0.9f, 0.14f, 0.9f, 0, 0.2f, 0.9f, 1.0f);
    DC(wxp, t + 0.17f, wzp, 0.45f, 0.06f, 0.45f, animT * 2.0f, 1, 1, 1);
  }
  for (int k = 0; k < nm; k++) {
    if (!mines[k].alive || cstate[mines[k].iz][mines[k].ix] == 3) continue;
    float wxm = wx(mines[k].ix), wzm = wx(mines[k].iz), t = cellTop(mines[k].ix, mines[k].iz);
    float bl = 0.5f + 0.5f * sinf(animT * 4.0f + k);
    DC(wxm, t + 0.04f, wzm, 0.8f, 0.05f, 0.8f, 0, 0.45f * bl, 0.1f, 0.6f * bl);
    DC(wxm, t + 0.07f, wzm, 0.6f, 0.05f, 0.6f, 0, 0.0f, 0.0f, 0.0f);
  }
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

// =====================================================================
//  2D UI (batched rectangles + tiny pixel font)
// =====================================================================
static int uiBase, uiN, uiCap;
static int uiNTop, uiNDyn, uiNBot;

static void uiBegin(int base, int cap) { uiBase = base; uiN = 0; uiCap = cap; }
static void uiRect(float x, float y, float w, float h, float r, float g, float b) {
  if (uiN + 6 > uiCap || w <= 0 || h <= 0) return;
  Vtx *v = &vbo[uiBase + uiN];
  float x1 = x + w, y1 = y + h;
  float P[6][2] = { {x,y}, {x1,y}, {x1,y1}, {x,y}, {x1,y1}, {x,y1} };
  for (int i = 0; i < 6; i++) { v[i].x = P[i][0]; v[i].y = P[i][1]; v[i].z = 0.5f; v[i].r = r; v[i].g = g; v[i].b = b; v[i].a = 1.0f; }
  uiN += 6;
}

static const char FONT_CH[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ/-:+><.!%()";
static const unsigned char FONT_G[][5] = {
  {7,5,5,5,7}, {2,6,2,2,7}, {7,1,7,4,7}, {7,1,7,1,7}, {5,5,7,1,1},
  {7,4,7,1,7}, {7,4,7,5,7}, {7,1,1,1,1}, {7,5,7,5,7}, {7,5,7,1,7},          // 0-9
  {2,5,7,5,5}, {6,5,6,5,6}, {3,4,4,4,3}, {6,5,5,5,6}, {7,4,7,4,7},          // A-E
  {7,4,7,4,4}, {3,4,5,5,3}, {5,5,7,5,5}, {7,2,2,2,7}, {1,1,1,5,2},          // F-J
  {5,5,6,5,5}, {4,4,4,4,7}, {5,7,7,5,5}, {6,5,5,5,5}, {2,5,5,5,2},          // K-O
  {6,5,6,4,4}, {2,5,5,6,3}, {6,5,6,5,5}, {3,4,2,1,6}, {7,2,2,2,2},          // P-T
  {5,5,5,5,7}, {5,5,5,5,2}, {5,5,7,7,5}, {5,5,2,5,5}, {5,5,2,2,2}, {7,1,2,4,7}, // U-Z
  {1,1,2,4,4}, {0,0,7,0,0}, {0,2,0,2,0}, {0,2,7,2,0}, {4,2,1,2,4}, {1,2,4,2,1},   // / - : + > <
  {0,0,0,0,2}, {2,2,2,0,2}, {5,1,2,4,5}, {1,2,2,2,1}, {4,2,2,2,4}                 // . ! % ( )
};
static const unsigned char FONT_BLANK[5] = { 0, 0, 0, 0, 0 };
static const unsigned char *glyph(char c) {
  if (c >= 'a' && c <= 'z') c -= 32;
  for (int i = 0; FONT_CH[i]; i++) if (FONT_CH[i] == c) return FONT_G[i];
  return FONT_BLANK;
}
static float textW(const char *s, float sc) { return (float)strlen(s) * 4.0f * sc - sc; }
static void uiText(const char *s, float x, float y, float sc, float r, float g, float b) {
  for (; *s; s++, x += 4.0f * sc) {
    const unsigned char *gl = glyph(*s);
    for (int row = 0; row < 5; row++) {
      int c = 0;
      while (c < 3) {
        if (gl[row] & (4 >> c)) {
          int run = 1; while (c + run < 3 && (gl[row] & (4 >> (c + run)))) run++;
          uiRect(x + c * sc, y + row * sc, run * sc, sc, r, g, b);
          c += run;
        } else c++;
      }
    }
  }
}
static void uiTextC(const char *s, float cx, float y, float sc, float r, float g, float b) { uiText(s, cx - textW(s, sc) * 0.5f, y, sc, r, g, b); }
static void uiTextR(const char *s, float rx, float y, float sc, float r, float g, float b) { uiText(s, rx - textW(s, sc), y, sc, r, g, b); }
static void uiPanel(float x, float y, float w, float h, float fr, float fg, float fb, float br, float bg, float bb) {
  uiRect(x, y, w, h, br, bg, bb); uiRect(x + 2, y + 2, w - 4, h - 4, fr, fg, fb);
}
static void uiHeart(float x, float y, float s, float r, float g, float b) {
  uiRect(x, y, s * 0.4f, s * 0.4f, r, g, b); uiRect(x + s * 0.6f, y, s * 0.4f, s * 0.4f, r, g, b);
  uiRect(x, y + s * 0.3f, s, s * 0.4f, r, g, b); uiRect(x + s * 0.2f, y + s * 0.65f, s * 0.6f, s * 0.2f, r, g, b);
  uiRect(x + s * 0.4f, y + s * 0.85f, s * 0.2f, s * 0.15f, r, g, b);
}

// top screen overlay (rebuilt every frame)
static void buildTopHUD(void) {
  uiBegin(UIT_OFF, UIT_MAX);
  char buf[48];
  if (state == S_TITLE) {
    uiTextC("NULLSCAPE", 200, 44, 9, 0.85f, 0.95f, 1.0f);
    uiTextC("3DS EDITION", 200, 100, 3, 0.4f, 0.8f, 0.9f);
    if (((int)(animT * 2)) & 1) uiTextC("PRESS A", 200, 190, 4, 1.0f, 1.0f, 1.0f);
  } else if (state == S_PLAY) {
    for (int i = 0; i < lives; i++) uiHeart(8 + i * 14.0f, 8, 11, 1.0f, 0.4f, 0.6f);
    float frac = (phase == P_COLLECT) ? (ngReg ? (float)giftsGot / ngReg : 0) : fmaxf(0.0f, 1.0f - rushT / rushMax);
    uiRect(110, 8, 180, 10, 0.06f, 0.05f, 0.30f);
    uiRect(110, 8, 180 * frac, 10, 0.78f, 0.62f, 0.98f);
    snprintf(buf, sizeof buf, "%d / %d", giftsGot, ngReg);
    uiTextC(buf, 200, 204, 3, 0.95f, 0.95f, 0.95f);
    snprintf(buf, sizeof buf, "X %d", goldGot);
    uiTextR(buf, 394, 22, 2, 1.0f, 0.85f, 0.2f);
    snprintf(buf, sizeof buf, "MUSIC: KENOPHOBIA%s", phase == P_RUSH ? " - COLLAPSE" : "");
    uiText(buf, 6, 228, 2, 0.65f, 0.78f, 0.82f);
    if (titleT > 0) {
      float f = fminf(1.0f, titleT);
      snprintf(buf, sizeof buf, "LEVEL %d", level);
      uiTextC(buf, 200, 70, 7, 0.9f * f, 0.92f * f, 0.95f * f);
    }
    if (msgT > 0) uiTextC(msgText, 200, 150, 2, 1.0f, 0.9f, 0.5f);
  }
  uiNTop = uiN;
  if (uiN) GSPGPU_FlushDataCache(&vbo[UIT_OFF], uiN * sizeof(Vtx));
}

// bottom screen: static layer (rebuilt when something changes)
static void buildBottomStatic(void) {
  uiBegin(UIB_OFF, UIB_MAX);
  char buf[64];
  uiRect(0, 0, 320, 240, 0.03f, 0.07f, 0.10f);
  uiRect(0, 0, 320, 22, 0.05f, 0.17f, 0.22f);
  uiRect(0, 22, 320, 2, 0.20f, 0.60f, 0.65f);
  uiText("NULLSCAPE", 8, 6, 2, 0.75f, 0.95f, 1.0f);
  if (state == S_PLAY) { snprintf(buf, sizeof buf, "LEVEL %d", level); uiTextR(buf, 312, 6, 2, 1.0f, 0.95f, 0.7f); }
  switch (state) {
    case S_TITLE: {
      uiTextC("CHOOSE YOUR CLASS", 160, 34, 2, 0.8f, 0.9f, 0.95f);
      static const char *L1[2] = { "AIR DIVE", "LONG DASH" }, *L2[2] = { "FAST DASH", "TANKS 1 MINE" }, *L3[2] = { "FREE", "FREE" };
      for (int c = 0; c < 2; c++) {
        float x = 12 + c * 156, sel = (c == cls);
        uiPanel(x, 56, 140, 110, sel ? 0.08f : 0.05f, sel ? 0.22f : 0.10f, sel ? 0.28f : 0.13f, sel ? 0.4f : 0.15f, sel ? 0.95f : 0.30f, sel ? 0.95f : 0.35f);
        uiTextC(clsName[c], x + 70, 66, 3, sel ? 1.0f : 0.6f, sel ? 1.0f : 0.7f, sel ? 1.0f : 0.75f);
        uiTextC(L1[c], x + 70, 100, 2, 0.6f, 0.9f, 0.7f);
        uiTextC(L2[c], x + 70, 120, 2, 0.6f, 0.9f, 0.7f);
        uiTextC(L3[c], x + 70, 144, 2, 0.9f, 0.8f, 0.4f);
      }
      uiTextC("LEFT/RIGHT: SELECT   A: START", 160, 180, 2, 0.8f, 0.85f, 0.9f);
      snprintf(buf, sizeof buf, "BEST LEVEL: %d", bestLevel);
      uiTextC(buf, 160, 204, 2, 1.0f, 0.85f, 0.4f);
      uiTextC("SELECT: MUSIC   START: QUIT", 160, 224, 2, 0.5f, 0.6f, 0.65f);
      break; }
    case S_PLAY: {
      uiRect(6, 30, 152, 152, 0.20f, 0.55f, 0.60f); uiRect(8, 32, 148, 148, 0.02f, 0.04f, 0.06f);
      uiText("GIFTS", 168, 32, 2, 0.6f, 0.85f, 0.9f);
      snprintf(buf, sizeof buf, "%d/%d", giftsGot, ngReg); uiTextR(buf, 312, 32, 2, 1, 1, 1);
      uiRect(168, 48, 144, 8, 0.10f, 0.12f, 0.20f);
      uiText("GOLD", 168, 62, 2, 1.0f, 0.85f, 0.3f);
      snprintf(buf, sizeof buf, "%d", goldGot); uiTextR(buf, 312, 62, 2, 1.0f, 0.9f, 0.5f);
      uiText("WALLET", 168, 80, 2, 1.0f, 0.85f, 0.3f);
      snprintf(buf, sizeof buf, "%d", wallet); uiTextR(buf, 312, 80, 2, 1.0f, 0.9f, 0.5f);
      uiText("DASH", 168, 100, 2, 0.6f, 0.85f, 0.9f);
      uiRect(168, 116, 144, 8, 0.10f, 0.12f, 0.20f);
      uiText("AIR JUMPS", 168, 130, 2, 0.6f, 0.85f, 0.9f);
      for (int i = 0; i < airMax && i < 6; i++) uiRect(280 + i * 6.0f, 132, 4, 6, 0.2f, 0.4f, 0.4f);
      uiText("LIVES", 168, 148, 2, 1.0f, 0.5f, 0.7f);
      for (int i = 0; i < lives; i++) uiHeart(250 + i * 13.0f, 148, 11, 1.0f, 0.4f, 0.6f);
      uiText(clsName[cls], 168, 166, 2, 0.8f, 0.8f, 0.9f);
      uiTextR(cls == 1 ? (shield ? "SHIELD" : "NO SHIELD") : "AIR DIVE", 312, 166, 2, cls == 1 && shield ? 0.5f : 0.7f, cls == 1 && shield ? 0.8f : 0.7f, 1.0f);
      uiRect(6, 190, 308, 22, 0.05f, 0.13f, 0.17f);
      const char *obj = (phase == P_RUSH) ? "RUSH! REACH THE GREEN EXIT" : (beaconOn ? "GO TO THE GOLD ALTAR" : "COLLECT EVERY GIFT");
      uiTextC(obj, 160, 197, 2, phase == P_RUSH ? 1.0f : 0.9f, phase == P_RUSH ? 0.6f : 0.95f, phase == P_RUSH ? 0.3f : 0.9f);
      uiTextC("B JUMP  A DASH  L/R CAMERA", 160, 220, 2, 0.5f, 0.6f, 0.65f);
      break; }
    case S_VOTE: {
      uiTextC("VOTE FOR THE NEXT LEVEL", 160, 32, 2, 0.8f, 0.9f, 0.95f);
      for (int i = 0; i < 3; i++) {
        float y = 52 + i * 56, sel = (i == vsel); int curse = vopt[i] >= 3;
        uiPanel(10, y, 300, 48, sel ? 0.08f : 0.05f, sel ? 0.20f : 0.09f, sel ? 0.26f : 0.12f, sel ? 0.5f : 0.15f, sel ? 1.0f : 0.30f, sel ? 0.9f : 0.35f);
        uiText(sel ? ">" : " ", 16, y + 8, 3, 1, 1, 0.5f);
        uiText(curse ? "CURSE" : "ENEMY", 40, y + 6, 2, curse ? 0.8f : 1.0f, curse ? 0.5f : 0.4f, curse ? 1.0f : 0.4f);
        uiText(voteName[vopt[i]], 40, y + 26, 2, 1, 1, 1);
      }
      uiTextC("UP/DOWN: MOVE   A: PICK", 160, 224, 2, 0.5f, 0.6f, 0.65f);
      break; }
    case S_SHOP: {
      uiTextC("UPGRADE SHOP", 160, 30, 2, 0.8f, 0.9f, 0.95f);
      snprintf(buf, sizeof buf, "GOLD: %d", wallet); uiTextR(buf, 312, 30, 2, 1.0f, 0.9f, 0.4f);
      static const char *N[5] = { "SPEED +10%", "EXTRA AIR JUMP", "DASH COOLDOWN -0.1", "EXTRA LIFE", "LEAVE SHOP" };
      static const int C[5] = { 3, 4, 3, 5, 0 };
      for (int i = 0; i < 5; i++) {
        float y = 46 + i * 36; int sel = (i == shopSel), can = (wallet >= C[i]);
        uiPanel(10, y, 300, 31, sel ? 0.08f : 0.05f, sel ? 0.20f : 0.09f, sel ? 0.26f : 0.12f, sel ? 0.5f : 0.15f, sel ? 1.0f : 0.30f, sel ? 0.9f : 0.35f);
        uiText(N[i], 18, y + 9, 2, can || i == 4 ? 1.0f : 0.5f, can || i == 4 ? 1.0f : 0.5f, can || i == 4 ? 1.0f : 0.55f);
        if (i < 4) { snprintf(buf, sizeof buf, "%d", C[i]); uiTextR(buf, 302, y + 9, 2, can ? 1.0f : 0.8f, can ? 0.9f : 0.4f, can ? 0.3f : 0.4f); }
      }
      snprintf(buf, sizeof buf, "SPD %d%%  AIR %d  LIVES %d", (int)(spdMul * 100), airMax, lives);
      uiTextC(buf, 160, 228, 2, 0.5f, 0.65f, 0.7f);
      break; }
    case S_OVER:
      uiTextC("YOU DIED", 160, 50, 5, 1.0f, 0.3f, 0.35f);
      snprintf(buf, sizeof buf, "REACHED LEVEL %d", level); uiTextC(buf, 160, 110, 2, 1, 1, 1);
      snprintf(buf, sizeof buf, "BEST LEVEL %d", bestLevel); uiTextC(buf, 160, 134, 2, 1.0f, 0.85f, 0.4f);
      snprintf(buf, sizeof buf, "GIFTS COLLECTED %d", totalGifts); uiTextC(buf, 160, 158, 2, 0.8f, 0.9f, 0.95f);
      uiTextC("PRESS A", 160, 200, 3, 1, 1, 1);
      break;
  }
  uiNBot = uiN;
  GSPGPU_FlushDataCache(&vbo[UIB_OFF], uiN * sizeof(Vtx));
}

// bottom screen: dynamic layer (every frame)
static float mapX(float wxp) { return mox + (wxp / CELL + GW / 2.0f - minX) * ms; }
static float mapY(float wzp) { return moy + (wzp / CELL + GH / 2.0f - minZ) * ms; }
static void buildBottomDyn(void) {
  uiBegin(UID_OFF, UID_MAX);
  if (state == S_PLAY) {
    float pulse = 0.5f + 0.5f * sinf(animT * 6.0f);
    for (int i = 0; i < ng; i++) {
      Gift *g = &gifts[i]; if (g->got || cellTop(g->ix, g->iz) < -1e8f) continue;
      float x = mapX(wx(g->ix)), y = mapY(wx(g->iz));
      if (g->gold) uiRect(x - 1.5f, y - 1.5f, 3.5f, 3.5f, 1.0f, 0.85f, 0.1f); else uiRect(x - 1, y - 1, 2.2f, 2.2f, 1.0f, 0.5f, 0.85f);
    }
    if (beaconOn) uiRect(mapX(wx(cenX)) - 2.5f, mapY(wx(cenZ)) - 2.5f, 5, 5, 1.0f, 0.9f * pulse + 0.1f, 0.2f);
    if (phase == P_RUSH) uiRect(mapX(wx(exitX)) - 3, mapY(wx(exitZ)) - 3, 6, 6, 0.3f, 1.0f, 0.5f * pulse + 0.4f);
    for (int i = 0; i < ne; i++) {
      float x = mapX(en[i].x), y = mapY(en[i].z);
      uiRect(x - 2, y - 2, 4, 4, en[i].type == 0 ? 0.8f : 1.0f, en[i].type == 2 ? 0.3f : 0.1f, en[i].type == 1 ? 0.9f : 0.5f);
    }
    uiRect(mapX(px) - 2.5f, mapY(pz) - 2.5f, 5, 5, 1, 1, 1);
    uiRect(mapX(px) + fdx * 4 - 1, mapY(pz) + fdz * 4 - 1, 2, 2, 0.4f, 1.0f, 1.0f);
    // bars
    float gf = ngReg ? (float)giftsGot / ngReg : 0;
    uiRect(168, 48, 144 * gf, 8, 0.78f, 0.62f, 0.98f);
    float df = dashCdMax > 0 ? 1.0f - fmaxf(0.0f, dashCd) / dashCdMax : 1.0f;
    uiRect(168, 116, 144 * df, 8, df >= 1.0f ? 0.3f : 0.9f, df >= 1.0f ? 1.0f : 0.7f, df >= 1.0f ? 0.8f : 0.2f);
    for (int i = 0; i < airMax && i < 6; i++) if (i < airLeft) uiRect(280 + i * 6.0f, 132, 4, 6, 0.4f, 1.0f, 0.9f);
    if (phase == P_RUSH) uiRect(6, 186, 308 * fmaxf(0.0f, 1.0f - rushT / rushMax), 3, 0.78f, 0.62f, 0.98f);
  }
  uiNDyn = uiN;
  if (uiN) GSPGPU_FlushDataCache(&vbo[UID_OFF], uiN * sizeof(Vtx));
}

static void drawBatch(int off, int n) {
  if (n <= 0) return;
  C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, uProj, &gvp);
  C3D_FVUnifSet(GPU_VERTEX_SHADER, uTint, 1, 1, 1, 1);
  C3D_DrawArrays(GPU_TRIANGLES, off, n);
}

static void renderEye(C3D_RenderTarget *t, float side, float iod) {
  C3D_RenderTargetClear(t, C3D_CLEAR_ALL, 0x07161FFF, 0);
  C3D_FrameDrawOn(t);
  C3D_Mtx proj, view;
  Mtx_PerspStereoTilt(&proj, C3D_AngleFromDegrees(52.0f), C3D_AspectRatioTop, 0.2f, 400.0f, side * iod, 10.0f, false);
  float dist = 8.0f, hgt = 4.6f;
  float shk = (shakeT > 0 ? shakeT * 0.35f : 0.0f) + (phase == P_RUSH && state == S_PLAY ? 0.02f : 0.0f);
  float ex = camX + sinf(cyaw) * dist + sinf(animT * 91.0f) * shk, ey = camY + hgt + cosf(animT * 77.0f) * shk, ez = camZ + cosf(cyaw) * dist;
  Mtx_LookAt(&view, FVec3_New(ex, ey, ez), FVec3_New(camX, camY + 0.5f, camZ), FVec3_New(0, 1, 0), false);
  Mtx_Multiply(&gvp, &proj, &view);
  drawWorld();
  if (uiNTop > 0) {
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
    Mtx_OrthoTilt(&gvp, 0.0f, 400.0f, 240.0f, 0.0f, 0.0f, 1.0f, true);
    drawBatch(UIT_OFF, uiNTop);
    C3D_DepthTest(true, GPU_GREATER, GPU_WRITE_ALL);
  }
}

static void renderBottom(C3D_RenderTarget *t) {
  C3D_RenderTargetClear(t, C3D_CLEAR_ALL, 0x070F14FF, 0);
  C3D_FrameDrawOn(t);
  C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
  Mtx_OrthoTilt(&gvp, 0.0f, 320.0f, 240.0f, 0.0f, 0.0f, 1.0f, true);
  drawBatch(UIB_OFF, uiNBot);
  if (state == S_PLAY) drawBatch(MINI_OFF, nMini * 6);
  drawBatch(UID_OFF, uiNDyn);
  C3D_DepthTest(true, GPU_GREATER, GPU_WRITE_ALL);
}

int main(void) {
  gfxInitDefault();
  osSetSpeedupEnable(true);
  C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);

  C3D_RenderTarget *topL = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
  C3D_RenderTargetSetOutput(topL, GFX_TOP, GFX_LEFT, DISPLAY_TRANSFER_FLAGS);
  C3D_RenderTarget *topR = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
  C3D_RenderTargetSetOutput(topR, GFX_TOP, GFX_RIGHT, DISPLAY_TRANSFER_FLAGS);
  C3D_RenderTarget *botT = C3D_RenderTargetCreate(240, 320, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
  C3D_RenderTargetSetOutput(botT, GFX_BOTTOM, GFX_LEFT, DISPLAY_TRANSFER_FLAGS);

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
  vc = CUBE_OFF; { float w[3] = { 1, 1, 1 }; emitBox(0, 0, 0, 0.5f, 0.5f, 0.5f, w, w); }
  vc = OCT_OFF; emitOcta(0, 0, 0, 1, 1, 1, 1, 1, 1);
  vc = QUAD_OFF; { float q[4][3] = { {-.5f,-.5f,0}, {.5f,-.5f,0}, {.5f,.5f,0}, {-.5f,.5f,0} }; quad4(q, 1, 1, 1); }
  bakeOcean();

  audioInit();

  level = 1; cls = 0; airMax = 0; lives = 3;
  newLevel();
  state = S_TITLE;

  u64 last = osGetTime(); int lastStereo = -1;
  while (aptMainLoop()) {
    hidScanInput();
    u32 kDown = hidKeysDown(), kHeld = hidKeysHeld();
    if (kDown & KEY_START) break;
    if (kDown) dirty = 1;
    if (kDown & KEY_SELECT) { musicOn = !musicOn; sfx(SFX_CLICK); }

    u64 now = osGetTime(); float dt = (now - last) / 1000.0f; last = now;
    if (dt < 0.001f) dt = 0.001f; if (dt > 0.033f) dt = 0.033f;
    animT += dt;

    switch (state) {
      case S_TITLE:
        if (kDown & (KEY_DLEFT | KEY_DRIGHT)) { cls = 1 - cls; sfx(SFX_CLICK); }
        if (kDown & KEY_A) { sfx(SFX_SELECT); resetRun(); }
        cyaw += dt * 0.3f;
        break;
      case S_PLAY:
        updatePlay(dt, kDown, kHeld);
        botTimer += dt; if (botTimer > 0.3f) { botTimer = 0; dirty = 1; }
        break;
      case S_VOTE:
        if (kDown & KEY_DDOWN) { vsel = (vsel + 1) % 3; sfx(SFX_CLICK); }
        if (kDown & KEY_DUP) { vsel = (vsel + 2) % 3; sfx(SFX_CLICK); }
        if (kDown & KEY_A) { sfx(SFX_SELECT); applyVote(vopt[vsel]); newLevel(); state = S_PLAY; }
        cyaw += dt * 0.3f;
        break;
      case S_SHOP:
        if (kDown & KEY_DDOWN) { shopSel = (shopSel + 1) % 5; sfx(SFX_CLICK); }
        if (kDown & KEY_DUP) { shopSel = (shopSel + 4) % 5; sfx(SFX_CLICK); }
        if (kDown & KEY_A) {
          static const int C[4] = { 3, 4, 3, 5 };
          if (shopSel == 4) { sfx(SFX_SELECT); nextStage(); }
          else if (wallet >= C[shopSel]) {
            wallet -= C[shopSel]; sfx(SFX_COIN);
            if (shopSel == 0) spdMul += 0.10f;
            else if (shopSel == 1) airMax++;
            else if (shopSel == 2) dashCdBase += 0.1f;
            else if (lives < 5) lives++;
          } else sfx(SFX_ERR);
        }
        cyaw += dt * 0.3f;
        break;
      case S_OVER:
        if (kDown & KEY_A) { sfx(SFX_SELECT); state = S_TITLE; }
        cyaw += dt * 0.3f;
        break;
    }
    updateParts(dt);
    audioUpdate();

    float kx = 1.0f - expf(-dt * 8.0f), ky = 1.0f - expf(-dt * 4.0f);
    camX += (px - camX) * kx; camZ += (pz - camZ) * kx; camY += ((py + 1.0f) - camY) * ky;

    float slider = osGet3DSliderState();
    int stereo = slider > 0.02f;
    if (stereo != lastStereo) { gfxSet3D(stereo); lastStereo = stereo; }
    float iod = slider * 0.4f;

    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    // the GPU is idle here, so it is safe to rewrite vertex data
    if (needBake) bakeAll(); else rebakeMoving();
    buildTopHUD();
    buildBottomDyn();
    if (dirty) { buildBottomStatic(); dirty = 0; }
    renderEye(topL, -1.0f, iod);
    if (stereo) renderEye(topR, 1.0f, iod);
    renderBottom(botT);
    C3D_FrameEnd(0);
  }

  if (audioOk) ndspExit();
  linearFree(vbo);
  shaderProgramFree(&program);
  DVLB_Free(vsh_dvlb);
  C3D_Fini();
  gfxExit();
  return 0;
}
