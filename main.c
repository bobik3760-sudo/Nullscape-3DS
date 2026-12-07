// Nullscape 3DS - a small homebrew take on the Nullscape loop.
// Collect gifts -> touch Beacon -> Rush (golden gifts + crumbling map) -> reach Exit.
// Build with devkitARM + libctru + citro2d.

#include <3ds.h>
#include <citro2d.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>

#define TS 16
#define MW 25
#define MH 15
#define MAXG 30
#define MAXE 24
#define RND(n) (rand() % (n))

enum { T_VOID, T_FLOOR, T_MINE, T_EXIT, T_BEACON };
enum { S_TITLE, S_PLAY, S_VOTE, S_SHOP, S_OVER };
enum { P_COLLECT, P_RUSH };

typedef struct { float x, y; int got, gold; } Gift;
typedef struct { float x, y, vx, vy; int type, t; } Enemy;

static int tile[MH][MW], crumb[MH][MW];
static Gift gifts[MAXG]; static int ng;
static Enemy en[MAXE];   static int ne;

static float px, py, fx = 1, fy = 0;
static int dashT, dashCd, stun, shield;
static int cls;                       // 0 Diver, 1 Charger
static int level, state, phase, goldGot, wallet, collapseT, beaconOn;

// run modifiers (from votes / shop)
static int extraChasers, springers;
static float enemySpd = 0.6f, spdMul = 1.0f;
static int collapseDelay = 24, dashCdBase = 0;

static int vopt[3], vsel, shopSel, dirty = 1;

static const char *clsName[2] = { "Diver", "Charger" };
static const char *voteName[5] = {
  "Enemy: Chaser (+1)", "Enemy: Springer (+1)",
  "Curse: Enemies faster", "Curse: You are slower", "Curse: Faster collapse"
};

static int tileAt(float x, float y) {
  int tx = (int)floorf(x / TS), ty = (int)floorf(y / TS);
  if (tx < 0 || ty < 0 || tx >= MW || ty >= MH) return T_VOID;
  return tile[ty][tx];
}

static void randFloor(float *ox, float *oy, float avoidX, float avoidY, float minDist) {
  for (int i = 0; i < 200; i++) {
    int tx = 1 + RND(MW - 2), ty = 1 + RND(MH - 2);
    if (tile[ty][tx] != T_FLOOR) continue;
    float cx = tx * TS + TS / 2, cy = ty * TS + TS / 2;
    if (hypotf(cx - avoidX, cy - avoidY) < minDist) continue;
    *ox = cx; *oy = cy; return;
  }
  *ox = (MW / 2) * TS + 8; *oy = (MH / 2) * TS + 8;
}

static void newLevel(void) {
  memset(tile, 0, sizeof tile);
  memset(crumb, 0, sizeof crumb);
  for (int y = 1; y < MH - 1; y++)
    for (int x = 1; x < MW - 1; x++) tile[y][x] = T_FLOOR;

  px = 2 * TS + 8; py = (MH / 2) * TS + 8;
  dashT = dashCd = stun = 0; shield = (cls == 1);
  phase = P_COLLECT; goldGot = 0; collapseT = 0; beaconOn = 0;

  // tripmines
  int mines = 6 + level;
  for (int i = 0; i < mines; i++) {
    float mx, my; randFloor(&mx, &my, px, py, 48);
    if (hypotf(mx - (MW / 2) * TS - 8, my - (MH / 2) * TS - 8) < 24) continue;
    tile[(int)(my / TS)][(int)(mx / TS)] = T_MINE;
  }

  // gifts
  ng = 5 + level / 2; if (ng > MAXG - 8) ng = MAXG - 8;
  for (int i = 0; i < ng; i++) {
    randFloor(&gifts[i].x, &gifts[i].y, px, py, 32);
    gifts[i].got = 0; gifts[i].gold = 0;
  }

  // enemies
  ne = 0;
  int chasers = 1 + extraChasers;
  for (int i = 0; i < chasers + springers && ne < MAXE; i++) {
    Enemy *e = &en[ne++];
    randFloor(&e->x, &e->y, px, py, 110);
    e->type = (i < chasers) ? 0 : 1; e->t = RND(60); e->vx = e->vy = 0;
  }
  dirty = 1;
}

static void startVote(void) {
  int n = 0;
  while (n < 3) {
    int v = RND(5), dup = 0;
    for (int i = 0; i < n; i++) if (vopt[i] == v) dup = 1;
    if (!dup) vopt[n++] = v;
  }
  vsel = 0; state = S_VOTE; dirty = 1;
}

static void applyVote(int v) {
  switch (v) {
    case 0: extraChasers++; break;
    case 1: springers++; break;
    case 2: enemySpd += 0.15f; break;
    case 3: spdMul -= 0.07f; if (spdMul < 0.5f) spdMul = 0.5f; break;
    case 4: collapseDelay -= 4; if (collapseDelay < 8) collapseDelay = 8; break;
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
  level = 1; wallet = 0; extraChasers = 0; springers = 0;
  enemySpd = 0.6f; spdMul = 1.0f; collapseDelay = 24; dashCdBase = 0;
  nextStage();
}

static void startRush(void) {
  phase = P_RUSH; beaconOn = 0;
  tile[MH / 2][MW / 2] = T_FLOOR;
  int golds = 6;
  for (int i = ng; i < ng + golds && i < MAXG; i++) {
    randFloor(&gifts[i].x, &gifts[i].y, px, py, 24);
    gifts[i].got = 0; gifts[i].gold = 1;
  }
  ng += golds; if (ng > MAXG) ng = MAXG;
  // exit on a random floor tile far from the player
  float ex, ey; randFloor(&ex, &ey, px, py, 140);
  tile[(int)(ey / TS)][(int)(ex / TS)] = T_EXIT;
  dirty = 1;
}

static void updateCollapse(void) {
  collapseT++;
  // crumbling tiles turn into void
  for (int y = 0; y < MH; y++) for (int x = 0; x < MW; x++)
    if (crumb[y][x] > 0 && --crumb[y][x] == 0 && (tile[y][x] == T_FLOOR || tile[y][x] == T_MINE))
      tile[y][x] = T_VOID;
  if (collapseT % collapseDelay == 0) {
    int per = 2 + level / 4;
    for (int k = 0; k < per; k++)
      for (int tries = 0; tries < 20; tries++) {
        int tx = 1 + RND(MW - 2), ty = 1 + RND(MH - 2);
        if ((tile[ty][tx] == T_FLOOR || tile[ty][tx] == T_MINE) && crumb[ty][tx] == 0) {
          crumb[ty][tx] = 40; break;
        }
      }
  }
}

static void updatePlay(u32 kDown, u32 kHeld) {
  circlePosition cp; hidCircleRead(&cp);
  float ix = cp.dx / 156.f, iy = -cp.dy / 156.f;
  if (fabsf(ix) < 0.12f) ix = 0;
  if (fabsf(iy) < 0.12f) iy = 0;
  if (kHeld & KEY_DLEFT)  ix = -1;
  if (kHeld & KEY_DRIGHT) ix = 1;
  if (kHeld & KEY_DUP)    iy = -1;
  if (kHeld & KEY_DDOWN)  iy = 1;
  float len = hypotf(ix, iy);
  if (len > 1) { ix /= len; iy /= len; }
  if (len > 0.15f) { fx = ix / (len > 1 ? 1 : len); fy = iy / (len > 1 ? 1 : len); }

  if (stun > 0) { stun--; ix = iy = 0; }

  if ((kDown & KEY_A) && dashCd <= 0 && stun <= 0) {
    dashT = (cls == 0) ? 9 : 12;
    dashCd = ((cls == 0) ? 40 : 65) - dashCdBase;
  }
  if (dashCd > 0) dashCd--;

  float nx, ny;
  if (dashT > 0) { dashT--; nx = fx * 4.6f; ny = fy * 4.6f; }
  else { nx = ix * 1.7f * spdMul; ny = iy * 1.7f * spdMul; }
  px += nx; py += ny;
  if (px < 2) px = 2;
  if (px > MW * TS - 2) px = MW * TS - 2;
  if (py < 2) py = 2;
  if (py > MH * TS - 2) py = MH * TS - 2;

  // tile effects
  int t = tileAt(px, py);
  if (t == T_VOID && dashT <= 0) { state = S_OVER; dirty = 1; return; }
  if (t == T_MINE) {
    if (shield) {
      shield = 0; stun = 40; dashT = 0;
      tile[(int)(py / TS)][(int)(px / TS)] = T_FLOOR;
    } else { state = S_OVER; dirty = 1; return; }
  }
  if (t == T_BEACON && phase == P_COLLECT) startRush();
  if (t == T_EXIT && phase == P_RUSH) { finishLevel(); return; }

  // gifts
  int remaining = 0;
  for (int i = 0; i < ng; i++) {
    if (gifts[i].got) continue;
    if (hypotf(gifts[i].x - px, gifts[i].y - py) < 9) {
      gifts[i].got = 1; if (gifts[i].gold) goldGot++;
      dirty = 1;
    } else if (!gifts[i].gold) remaining++;
  }
  if (phase == P_COLLECT && remaining == 0 && !beaconOn) {
    beaconOn = 1; tile[MH / 2][MW / 2] = T_BEACON; dirty = 1;
  }

  if (phase == P_RUSH) updateCollapse();

  // enemies
  for (int i = 0; i < ne; i++) {
    Enemy *e = &en[i];
    float dx = px - e->x, dy = py - e->y, d = hypotf(dx, dy);
    if (d < 0.01f) d = 0.01f;
    if (e->type == 0) {
      e->x += dx / d * enemySpd; e->y += dy / d * enemySpd;
    } else {
      e->t++;
      if (e->t < 60) { e->x += dx / d * 0.25f; e->y += dy / d * 0.25f; }
      else if (e->t == 60) { e->vx = dx / d * 3.2f; e->vy = dy / d * 3.2f; }
      else if (e->t < 76) { e->x += e->vx; e->y += e->vy; }
      else e->t = 0;
    }
    if (d < 9) { state = S_OVER; dirty = 1; return; }
  }
}

static void drawPlay(void) {
  for (int y = 0; y < MH; y++) for (int x = 0; x < MW; x++) {
    int t = tile[y][x]; if (t == T_VOID) continue;
    float X = x * TS, Y = y * TS;
    u32 c = ((x + y) & 1) ? C2D_Color32(42, 44, 70, 255) : C2D_Color32(50, 52, 82, 255);
    if (crumb[y][x] > 0) c = (crumb[y][x] & 4) ? C2D_Color32(220, 120, 40, 255) : C2D_Color32(140, 70, 30, 255);
    if (t == T_EXIT) c = C2D_Color32(60, 220, 110, 255);
    if (t == T_BEACON) c = C2D_Color32(255, 250, 190, 255);
    C2D_DrawRectSolid(X, Y, 0, TS, TS, c);
    if (t == T_MINE) C2D_DrawRectSolid(X + 6, Y + 6, 0, 4, 4, C2D_Color32(150, 40, 40, 255));
  }
  for (int i = 0; i < ng; i++) {
    if (gifts[i].got) continue;
    u32 c = gifts[i].gold ? C2D_Color32(255, 215, 0, 255) : C2D_Color32(255, 110, 190, 255);
    C2D_DrawRectSolid(gifts[i].x - 4, gifts[i].y - 4, 0, 8, 8, c);
  }
  for (int i = 0; i < ne; i++) {
    u32 c = en[i].type == 0 ? C2D_Color32(230, 50, 50, 255) : C2D_Color32(170, 70, 230, 255);
    C2D_DrawRectSolid(en[i].x - 5, en[i].y - 5, 0, 10, 10, c);
  }
  u32 pc = (stun > 0) ? C2D_Color32(255, 255, 255, 255)
         : (dashT > 0) ? C2D_Color32(120, 255, 255, 255) : C2D_Color32(40, 200, 230, 255);
  C2D_DrawRectSolid(px - 5, py - 5, 0, 10, 10, pc);
}

static void drawBottom(void) {
  printf("\x1b[2J");
  switch (state) {
    case S_TITLE:
      printf("\n  N U L L S C A P E   3 D S\n\n");
      printf("  Class: < %s >  (Left/Right)\n", clsName[cls]);
      printf("  %s\n\n", cls == 0 ? "Diver: fast dash (A)" : "Charger: long dash, survives 1 mine");
      printf("  A = start    START = exit\n");
      break;
    case S_PLAY: {
      int rem = 0; for (int i = 0; i < ng; i++) if (!gifts[i].got && !gifts[i].gold) rem++;
      printf("\n  Level %d   Class: %s\n  Golden gifts: %d   Wallet: %d\n\n", level, clsName[cls], goldGot, wallet);
      if (phase == P_COLLECT && !beaconOn) printf("  Collect gifts: %d left\n", rem);
      else if (phase == P_COLLECT) printf("  Touch the BEACON (center)!\n");
      else printf("  RUSH! Grab gold, reach the green EXIT!\n");
      printf("\n  Circle Pad/D-pad move, A dash\n");
      break; }
    case S_VOTE:
      printf("\n  VOTE (Up/Down, A to pick)\n\n");
      for (int i = 0; i < 3; i++) printf("  %s %s\n", i == vsel ? ">" : " ", voteName[vopt[i]]);
      break;
    case S_SHOP:
      printf("\n  SHOP   Gold: %d\n\n", wallet);
      printf("  %s Speed +10%%   (3)\n", shopSel == 0 ? ">" : " ");
      printf("  %s Dash cooldown -8 (3)\n", shopSel == 1 ? ">" : " ");
      printf("  %s Leave\n", shopSel == 2 ? ">" : " ");
      break;
    case S_OVER:
      printf("\n  YOU DIED on level %d\n\n  A = back to title\n", level);
      break;
  }
}

int main(void) {
  gfxInitDefault();
  C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
  C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
  C2D_Prepare();
  C3D_RenderTarget *top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
  consoleInit(GFX_BOTTOM, NULL);
  srand(time(NULL));
  state = S_TITLE;
  int frame = 0;

  while (aptMainLoop()) {
    hidScanInput();
    u32 kDown = hidKeysDown(), kHeld = hidKeysHeld();
    if (kDown & KEY_START) break;
    if (kDown) dirty = 1;

    switch (state) {
      case S_TITLE:
        if (kDown & (KEY_DLEFT | KEY_DRIGHT)) cls = 1 - cls;
        if (kDown & KEY_A) resetRun();
        break;
      case S_PLAY: updatePlay(kDown, kHeld); break;
      case S_VOTE:
        if (kDown & KEY_DDOWN) vsel = (vsel + 1) % 3;
        if (kDown & KEY_DUP) vsel = (vsel + 2) % 3;
        if (kDown & KEY_A) { applyVote(vopt[vsel]); newLevel(); state = S_PLAY; }
        break;
      case S_SHOP:
        if (kDown & KEY_DDOWN) shopSel = (shopSel + 1) % 3;
        if (kDown & KEY_DUP) shopSel = (shopSel + 2) % 3;
        if (kDown & KEY_A) {
          if (shopSel == 2) nextStage();
          else if (wallet >= 3) {
            wallet -= 3;
            if (shopSel == 0) spdMul += 0.10f; else dashCdBase += 8;
          }
        }
        break;
      case S_OVER:
        if (kDown & KEY_A) state = S_TITLE;
        break;
    }

    if (state == S_PLAY && ++frame % 15 == 0) dirty = 1;
    if (dirty) { drawBottom(); dirty = 0; }

    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C2D_TargetClear(top, C2D_Color32(8, 8, 16, 255));
    C2D_SceneBegin(top);
    if (state == S_PLAY) drawPlay();
    C3D_FrameEnd(0);
  }

  C2D_Fini(); C3D_Fini(); gfxExit();
  return 0;
}
