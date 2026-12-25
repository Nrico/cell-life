// Cell Life -- a tiny cellular-biology ecosystem
// LOLIN/Wemos D1 mini Lite (ESP8285) + LOLIN TFT 1.4" shield (ST7735 128x128)
//
// Species sharing a pond-water dish:
//   Alga   (green, square: rigid CELL WALL) chloroplasts: light + CO2 -> glucose + O2.
//          Swims toward the light by day, slows its metabolism at night, leaks spare sugar.
//   Amoeba (orange) endocytosis of glucose/amino acids, aerobic respiration needs O2.
//          Chemotaxis to food, aerotaxis toward oxygen when suffocating.
//   Hunter (purple, cilia) predator: phagocytosis of smaller cells.
//   Phage  (white +) virus: hijacks ribosomes, bursts the cell. Survivors gain
//          inherited resistance.
// Every cell runs a budget: glucose -> glycolysis (2 ATP) -> mitochondria (+28 ATP w/ O2),
// glucose -> amino acids -> ribosomes -> protein (growth). Protein doubled + enough sugar
// (G1 checkpoint) -> mitosis (pro/meta/ana/telophase) -> two daughters that mutate.
// Out of sugar -> autophagy -> starvation -> lysis that spills nutrients for others.
// Algae make the O2 amoebas need; amoebas make the CO2 algae need.
//
// Views cycle automatically: DISH -> INSIDE a cell (organelle tour) -> STATS.
// Serial 115200 commands: v=next view  f=drop food  n=next cell  s=stir/aerate
//                         t=tour on/off  a=auto-cycle on/off  p=pause  ?=help

#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>

#define TFT_CS D4
#define TFT_DC D3
#define TFT_RST -1

Adafruit_ST7735 tft(TFT_CS, TFT_DC, TFT_RST);
GFXcanvas16 *cv;

// ------------------------------------------------------------------ constants
static const int W = 128, H = 128, WH = 120;
static const int GS = 8, GW = 16, GH = 15, NG = GW * GH;
static const int MAXC = 16;
static const int MAXP = 70;
static const int MAXPH = 24;
static const int DAY = 2000;
static const int PH_LEN = 22;
static const float TWO_PI_F = 6.2831853f;

enum { GLU = 0, AMI = 1, PHAGE = 2 };
enum { ALGA = 0, AMOEBA = 1, HUNTER = 2 };
enum { C_NONE = 0, C_STARVED, C_AGE, C_LYSED, C_EATEN };

static inline uint16_t rgb(float r, float g, float b) {
  int R = r < 0 ? 0 : (r > 255 ? 255 : (int)r);
  int G = g < 0 ? 0 : (g > 255 ? 255 : (int)g);
  int B = b < 0 ? 0 : (b > 255 ? 255 : (int)b);
  return ((R & 0xF8) << 8) | ((G & 0xFC) << 3) | (B >> 3);
}
static inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
static inline int clampi(int v, int a, int b) { return v < a ? a : (v > b ? b : v); }

// fast xorshift RNG
static uint32_t rs = 0x12345678;
static inline uint32_t xr() { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static inline float frnd() { return (xr() & 0xFFFFFF) / 16777216.0f; }
static inline float uni(float a, float b) { return a + (b - a) * frnd(); }

static const uint16_t BLACK = 0, WHITE = 0xFFFF;
static uint16_t GREY, DIM, YEL, ORA, PINK, CYAN, RED, SKY;

struct Species {
  const char *name;
  float r0;
  uint8_t mito, chloro;
  float speed;
  uint16_t life;
  uint8_t R, G, B;
  uint16_t col, dark, edge;
};
static Species SP[3] = {
  {"Alga", 4.0f, 2, 4, 0.22f, 5200, 90, 220, 90, 0, 0, 0},
  {"Amoeba", 4.0f, 4, 0, 0.55f, 3800, 255, 150, 50, 0, 0, 0},
  {"Hunter", 6.5f, 6, 0, 0.85f, 4500, 200, 90, 255, 0, 0, 0},
};

struct Cell {
  uint16_t id;
  uint8_t sp, gen, mito, chloro, phase, pt, starve, ate, cause;
  uint16_t life, age, dig;
  int8_t think;
  bool alive, autoph;
  float x, y, vx, vy, r, speed, resist, glu, atp, aa, prot, virus, dir, axis;
  float resp, gly, photo, ribo;
};

struct Part { float x, y, vx, vy; uint16_t life; uint8_t kind; };
struct Ghost { float x, y, r; uint8_t ttl; };

static Cell cells[MAXC + 6];
static int ncell = 0;
static Part parts[MAXP + MAXPH];
static int npart = 0;
static Ghost ghosts[8];
static float O[NG], C[NG];
static uint16_t bgc[NG];
static uint16_t nextId = 1;

static uint32_t T = 0;
static int dayN = 1;
static float sun = 0.6f;
static char logm[6][22];
static uint16_t logc[6];
static int nlog = 0;
static char banner[22];
static uint16_t bcol;
static int bt = 0;
static uint8_t hist[120][4];
static int nhist = 0;
static int births = 0, deaths = 0, maxgen = 0;
static uint16_t sel = 0;

// ------------------------------------------------------------------ helpers
static void eventf(uint8_t r, uint8_t g, uint8_t b, const char *fmt, ...) {
  char buf[40];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  if (nlog == 6) {
    for (int i = 0; i < 5; i++) { memcpy(logm[i], logm[i + 1], 22); logc[i] = logc[i + 1]; }
    nlog = 5;
  }
  strncpy(logm[nlog], buf, 21); logm[nlog][21] = 0;
  logc[nlog] = rgb(r, g, b);
  nlog++;
  strncpy(banner, buf, 21); banner[21] = 0;
  bcol = rgb(r, g, b);
  bt = 45;
  Serial.printf("[%lu] %s\n", (unsigned long)T, buf);
}

static int nphage() {
  int k = 0;
  for (int i = 0; i < npart; i++) if (parts[i].kind == PHAGE) k++;
  return k;
}

static void spawn(float x, float y, uint8_t kind, float vx = 0, float vy = 0) {
  if (kind == PHAGE) {
    if (nphage() >= MAXPH || npart >= MAXP + MAXPH) return;
  } else if (npart - nphage() >= MAXP || npart >= MAXP + MAXPH) return;
  Part &p = parts[npart++];
  p.x = clampf(x, 1, 126); p.y = clampf(y, 1, WH - 2);
  p.vx = vx; p.vy = vy; p.kind = kind;
  p.life = kind == PHAGE ? 900 : 6000;
}

static int mut() { float r = frnd(); return r < 0.15f ? -1 : (r > 0.85f ? 1 : 0); }

static void initCell(Cell &c, uint8_t sp, float x, float y, const Cell *par) {
  memset(&c, 0, sizeof(Cell));
  c.id = nextId++;
  c.sp = sp; c.x = x; c.y = y;
  const Species &S = SP[sp];
  if (!par) {
    c.gen = 0; c.mito = S.mito; c.chloro = S.chloro; c.speed = S.speed; c.resist = 0.05f;
    c.life = (uint16_t)(S.life * uni(0.8f, 1.2f));
    c.glu = sp == HUNTER ? 3.0f : uni(1.2f, 2.2f); c.atp = uni(45, 65); c.aa = 0.4f;
    c.prot = uni(1.0f, 1.6f); c.virus = 0;
  } else {
    c.gen = par->gen < 250 ? par->gen + 1 : 250;
    c.mito = clampi(par->mito + mut(), 1, 10);
    c.chloro = sp == ALGA ? clampi(par->chloro + mut(), 1, 8) : 0;
    c.speed = clampf(par->speed * uni(0.9f, 1.1f), 0.1f, 1.2f);
    c.resist = par->resist;
    c.life = (uint16_t)clampf(par->life * uni(0.9f, 1.1f), 1500, 9000);
    c.glu = par->glu / 2; c.atp = par->atp / 2; c.aa = par->aa / 2; c.prot = par->prot / 2;
    c.virus = par->virus;
  }
  c.dir = uni(0, TWO_PI_F);
  c.think = xr() % 7;
  c.r = S.r0 * sqrtf(c.prot);
  c.alive = true;
}

static bool addCell(uint8_t sp, float x, float y) {
  if (ncell >= MAXC + 4) return false;
  initCell(cells[ncell++], sp, x, y, nullptr);
  return true;
}

static void counts(int n[3]) {
  n[0] = n[1] = n[2] = 0;
  for (int i = 0; i < ncell; i++) n[cells[i].sp]++;
}

static Cell *findCell(uint16_t id) {
  for (int i = 0; i < ncell; i++) if (cells[i].id == id) return &cells[i];
  return nullptr;
}

static Cell *selected() {
  Cell *c = findCell(sel);
  if (!c && ncell) { c = &cells[0]; sel = c->id; }
  return c;
}

static void nextSel() {
  if (!ncell) return;
  int idx = 0;
  for (int i = 0; i < ncell; i++) if (cells[i].id == sel) idx = i + 1;
  sel = cells[idx % ncell].id;
}

static void dropFood() {
  float x = uni(15, 113), y = uni(15, 105);
  for (int i = 0; i < 8; i++) spawn(x + uni(-6, 6), y + uni(-6, 6), i < 2 ? AMI : GLU);
  eventf(255, 230, 40, "Food dropped");
}

static void stir() {
  for (int i = 0; i < npart; i++) { parts[i].vx += uni(-3, 3); parts[i].vy += uni(-3, 3); }
  for (int i = 0; i < ncell; i++) { cells[i].vx += uni(-2, 2); cells[i].vy += uni(-2, 2); }
  for (int i = 0; i < NG; i++) O[i] += (0.6f - O[i]) * 0.5f;
  eventf(150, 210, 255, "Stirred + aerated");
}

// ------------------------------------------------------------------ simulation
static void fields() {
  const float D = 0.35f;
  for (int i = 0; i < NG; i++) {
    // in-place (Gauss-Seidel style) diffusion: saves RAM on the ESP8266
    int gx = i % GW, gy = i / GW, k = 0;
    float so = 0, sc = 0;
    if (gx > 0) { so += O[i - 1]; sc += C[i - 1]; k++; }
    if (gx < GW - 1) { so += O[i + 1]; sc += C[i + 1]; k++; }
    if (gy > 0) { so += O[i - GW]; sc += C[i - GW]; k++; }
    if (gy < GH - 1) { so += O[i + GW]; sc += C[i + GW]; k++; }
    float o = O[i], c = C[i];
    o += D * (so / k - o);
    c += D * (sc / k - c);
    float ex = i < GW ? 0.03f : 0.003f;      // gas exchange with air at the surface
    o += (0.30f - o) * ex;
    c += (0.15f - c) * ex;
    O[i] = o; C[i] = c;
    float L = sun * (1.0f - (i / GW) * 0.05f);
    bgc[i] = rgb(14 + c * 70, 12 + L * 34 + o * 18, 26 + o * 80);
  }
}

static void simInit() {
  for (int i = 0; i < NG; i++) { O[i] = 0.35f; C[i] = 0.20f; }
  for (int s = 0; s < 3; s++) {
    SP[s].col = rgb(SP[s].R, SP[s].G, SP[s].B);
  }
  SP[0].dark = rgb(20, 75, 25);  SP[0].edge = rgb(170, 255, 120);
  SP[1].dark = rgb(95, 45, 15);  SP[1].edge = rgb(255, 210, 140);
  SP[2].dark = rgb(60, 20, 85);  SP[2].edge = rgb(240, 170, 255);
  for (int i = 0; i < 5; i++) addCell(ALGA, uni(10, 118), uni(8, 50));
  for (int i = 0; i < 5; i++) addCell(AMOEBA, uni(10, 118), uni(50, 110));
  addCell(HUNTER, 64, 95);
  for (int i = 0; i < 40; i++) spawn(uni(2, 126), uni(30, 118), frnd() < 0.25f ? AMI : GLU);
  sel = cells[5].id;
  fields();
}

static void decide(Cell &c, int gi) {
  if (c.sp == ALGA) {
    if (sun > 0.1f && c.y > 26) c.dir = -1.5708f + uni(-0.9f, 0.9f);    // phototaxis
    else c.dir += uni(-1.2f, 1.2f);
    return;
  }
  if (c.sp == AMOEBA) {
    float best = 1600;
    int tgt = -1;
    if (c.glu < 3) {
      for (int i = 0; i < npart; i++) {
        if (parts[i].kind == PHAGE) continue;
        float dx = parts[i].x - c.x, dy = parts[i].y - c.y, d2 = dx * dx + dy * dy;
        if (d2 < best) { best = d2; tgt = i; }
      }
    }
    if (tgt >= 0) { c.dir = atan2f(parts[tgt].y - c.y, parts[tgt].x - c.x); return; }   // chemotaxis
    if (O[gi] < 0.12f) {                                                                 // aerotaxis
      float bo = O[gi]; int bj = gi;
      int gx = gi % GW, gy = gi / GW;
      const int nb[4] = {gx > 0 ? gi - 1 : gi, gx < GW - 1 ? gi + 1 : gi, gy > 0 ? gi - GW : gi, gy < GH - 1 ? gi + GW : gi};
      for (int j = 0; j < 4; j++) if (O[nb[j]] > bo) { bo = O[nb[j]]; bj = nb[j]; }
      if (bj != gi) { c.dir = atan2f((bj / GW) * 8 + 4 - c.y, (bj % GW) * 8 + 4 - c.x); return; }
    }
    c.dir += uni(-1.3f, 1.3f);                                                           // run & tumble
    return;
  }
  if (c.glu < 2.5f || c.atp < 70) {
    float best = 4500;
    Cell *tgt = nullptr;
    for (int i = 0; i < ncell; i++) {
      Cell &o = cells[i];
      if (o.sp == HUNTER || o.r >= c.r || !o.alive) continue;
      float dx = o.x - c.x, dy = o.y - c.y, d2 = dx * dx + dy * dy;
      if (d2 < best) { best = d2; tgt = &o; }
    }
    if (tgt) { c.dir = atan2f(tgt->y - c.y, tgt->x - c.x); return; }
  }
  c.dir += uni(-0.8f, 0.8f);
}

static void stepParts(float ax, float ay) {
  int k = 0;
  for (int i = 0; i < npart; i++) {
    Part p = parts[i];
    p.vx = p.vx * 0.9f + (frnd() - 0.5f) * 0.3f + ax * 0.06f;
    p.vy = p.vy * 0.9f + (frnd() - 0.5f) * 0.3f + ay * 0.06f;
    p.x += p.vx; p.y += p.vy;
    if (p.x < 1) { p.x = 1; p.vx = -p.vx; } else if (p.x > 126) { p.x = 126; p.vx = -p.vx; }
    if (p.y < 1) { p.y = 1; p.vy = -p.vy; } else if (p.y > WH - 2) { p.y = WH - 2; p.vy = -p.vy; }
    if (p.life > 0) p.life--;
    if (p.life > 0) parts[k++] = p;
  }
  npart = k;
}

static void stepCells(float ax, float ay) {
  for (int ci = 0; ci < ncell; ci++) {
    Cell &c = cells[ci];
    if (!c.alive) continue;
    int gx = clampi((int)c.x >> 3, 0, GW - 1), gy = clampi((int)c.y >> 3, 0, GH - 1);
    int gi = gy * GW + gx;
    float o = O[gi], co = C[gi];
    c.age++;
    if (c.ate) c.ate--;
    if (c.dig) c.dig--;
    // chloroplasts: photosynthesis
    float p = 0;
    if (c.chloro && sun > 0) {
      float L = sun * (1.0f - gy * 0.05f);
      p = c.chloro * 0.0065f * L * co / (co + 0.12f);
      c.glu += p; o += p * 0.8f; co -= p * 0.8f;
    }
    c.photo = p;
    // glycolysis (cytoplasm) + respiration (mitochondria), demand-driven
    float g = 0, rsp = 0;
    if (c.atp < 65 && c.glu > 0) {
      g = c.glu;
      float cap = 0.004f + 0.0016f * c.mito;
      if (g > cap) g = cap;
      c.glu -= g;
      rsp = g * o / (o + 0.08f);
      c.atp += 2 * g + 28 * rsp;
      o -= rsp * 0.6f;
      co += rsp * 0.6f + (g - rsp) * 0.3f;
    }
    c.gly = g; c.resp = rsp;
    // autophagy: out of sugar, burn amino acids then own protein
    c.autoph = false;
    if (c.glu < 0.05f && c.atp < 25) {
      if (c.aa > 0.01f) { c.aa -= 0.006f; c.glu += 0.006f; c.autoph = true; }
      else if (c.prot > 0.5f) { c.prot -= 0.002f; c.glu += 0.002f; c.autoph = true; }
    }
    // biosynthesis: glucose -> amino acids; ribosomes: amino acids -> protein
    c.ribo = 0;
    if (c.atp > 30) {
      if (c.aa < 0.5f && c.glu > 0.6f) { c.glu -= 0.003f; c.aa += 0.003f; c.atp -= 0.02f; }
      if (c.aa > 0 && c.prot < 2.05f && c.phase == 0) {
        float r = c.aa < 0.004f ? c.aa : 0.004f;
        c.aa -= r; c.prot += r; c.atp -= r * 18; c.ribo = r;
      }
    }
    // upkeep: ion pumps scale with size, organelles cost to maintain
    float cost = 0.03f + 0.0016f * c.r * c.r + 0.004f * c.mito + 0.003f * c.chloro;
    if (c.sp == ALGA && sun == 0) cost *= 0.55f;
    if (c.phase) cost += 0.08f;
    // phage takeover
    if (c.virus > 0) {
      c.virus += 0.01f; c.prot -= 0.0015f; cost += 0.04f;
      if (frnd() < c.resist * 0.006f) {
        c.virus = 0;
        c.resist = c.resist < 0.6f ? c.resist + 0.3f : 0.9f;
        eventf(120, 255, 200, "#%d beat phage", c.id);
      } else if (c.virus >= 6) { c.alive = false; c.cause = C_LYSED; }
    }
    c.atp -= cost;
    // algae leak spare sugar: food for others
    if (c.sp == ALGA && c.glu > 6) {
      c.glu -= 1;
      float a = uni(0, TWO_PI_F);
      spawn(c.x + cosf(a) * (c.r + 2), c.y + sinf(a) * (c.r + 2), GLU, cosf(a), sinf(a));
    }
    O[gi] = clampf(o, 0, 1); C[gi] = clampf(co, 0, 1);
    c.r = SP[c.sp].r0 * sqrtf(c.prot > 0.3f ? c.prot : 0.3f);
    // movement (cells round up and stop during mitosis)
    if (c.phase == 0) {
      if (--c.think <= 0) { c.think = 6; decide(c, gi); }
      float spd = c.speed * (c.atp < 8 ? 0.4f : 1.0f);
      if (c.sp == ALGA && sun == 0) spd = 0;
      c.vx += cosf(c.dir) * spd * 0.25f;
      c.vy += sinf(c.dir) * spd * 0.25f;
      c.atp -= spd * 0.06f;
    }
    c.vx = c.vx * 0.8f + ax * 0.03f;
    c.vy = c.vy * 0.8f + ay * 0.03f;
    c.x = clampf(c.x + c.vx, c.r, W - 1 - c.r);
    c.y = clampf(c.y + c.vy, c.r, WH - 1 - c.r);
  }
}

static void feed() {
  int k = 0;
  for (int i = 0; i < npart; i++) {
    Part &p = parts[i];
    bool eaten = false;
    for (int ci = 0; ci < ncell && !eaten; ci++) {
      Cell &c = cells[ci];
      if (!c.alive) continue;
      float r = c.r + 1, dx = p.x - c.x;
      if (dx > r || dx < -r) continue;
      float dy = p.y - c.y;
      if (dy > r || dy < -r) continue;
      if (dx * dx + dy * dy > r * r) continue;
      if (p.kind == PHAGE) {
        if (c.virus == 0 && frnd() < (1 - c.resist) * 0.6f) { c.virus = 1; eaten = true; }
        continue;
      }
      if (p.kind == GLU) {
        if (c.sp == HUNTER || c.glu > 5 || (c.sp == ALGA && c.glu > 3)) continue;
        c.glu += 1;
      } else {
        if (c.aa > 3) continue;
        c.aa += 1;
      }
      c.atp -= 0.5f;          // active transport through channel proteins
      c.ate = 14;
      eaten = true;
    }
    if (!eaten) parts[k++] = p;
  }
  npart = k;
}

static void interact() {
  for (int i = 0; i < ncell; i++) {
    Cell &a = cells[i];
    if (!a.alive) continue;
    for (int j = i + 1; j < ncell; j++) {
      Cell &b = cells[j];
      if (!b.alive) continue;
      float dx = b.x - a.x, dy = b.y - a.y, rr = a.r + b.r;
      if (dx > rr || dx < -rr || dy > rr || dy < -rr) continue;
      float d2 = dx * dx + dy * dy;
      if (d2 >= rr * rr) continue;
      float d = sqrtf(d2);
      if (d < 0.01f) d = 0.01f;
      Cell *h = nullptr, *pr = nullptr;
      if (a.sp == HUNTER && b.sp != HUNTER) { h = &a; pr = &b; }
      else if (b.sp == HUNTER && a.sp != HUNTER) { h = &b; pr = &a; }
      if (h && pr->r < h->r && h->glu < 4 && d < h->r + pr->r * 0.3f) {
        // phagocytosis
        h->glu += pr->glu + 0.5f;
        h->aa += pr->prot * 1.2f;
        h->dig = 200;
        if (pr->virus > 0 && frnd() > h->resist) h->virus = 1;
        pr->alive = false;
        pr->cause = C_EATEN;
        eventf(200, 90, 255, "Hunter ate #%d", pr->id);
        if (!a.alive) break;
        continue;
      }
      float push = (rr - d) * 0.3f, nx = dx / d * push, ny = dy / d * push;
      a.x -= nx; a.y -= ny; b.x += nx; b.y += ny;
    }
  }
}

static void die(Cell &c) {
  deaths++;
  if (c.cause == C_EATEN) return;
  for (int i = 0; i < 8; i++) if (ghosts[i].ttl == 0) { ghosts[i] = {c.x, c.y, c.r, 40}; break; }
  const char *nm = SP[c.sp].name;
  if (c.cause == C_LYSED) {
    for (int i = 0; i < 5; i++) {
      float a = uni(0, TWO_PI_F);
      spawn(c.x, c.y, PHAGE, cosf(a) * 1.5f, sinf(a) * 1.5f);
    }
    eventf(255, 255, 255, "Phage burst #%d", c.id);
  } else if (c.cause == C_AGE) {
    eventf(150, 150, 150, "%s#%d old age", nm, c.id);
  } else {
    eventf(255, 60, 40, "%s#%d starved", nm, c.id);
  }
  int ng = min(4, (int)c.glu + 1), na = min(4, (int)(c.prot * 1.5f));
  for (int i = 0; i < ng; i++) spawn(c.x + uni(-c.r, c.r), c.y + uni(-c.r, c.r), GLU);
  for (int i = 0; i < na; i++) spawn(c.x + uni(-c.r, c.r), c.y + uni(-c.r, c.r), AMI);
}

static void lifecycle() {
  int busy = ncell;
  for (int i = 0; i < ncell; i++) if (cells[i].phase) busy++;
  int n0 = ncell;
  for (int i = 0; i < n0; i++) {
    Cell &c = cells[i];
    if (c.alive) {
      if (c.atp <= 0) {
        c.atp = 0;
        if (++c.starve > 90) { c.alive = false; c.cause = C_STARVED; }
      } else if (c.starve) c.starve--;
      if (c.alive && c.age > c.life && c.phase == 0) { c.alive = false; c.cause = C_AGE; }
      if (c.alive && c.prot < 0.3f) { c.alive = false; c.cause = C_STARVED; }
    }
    if (!c.alive) { die(c); continue; }
    if (c.phase == 0) {
      // G1 checkpoint: enough protein, ATP and stored sugar to make two cells
      float need = c.sp == ALGA ? 3.0f : 1.2f;
      if (c.prot >= 2.0f && c.atp > 35 && c.glu > need && busy < MAXC && ncell < MAXC + 5) {
        c.phase = 1; c.pt = 0; c.axis = uni(0, 3.1416f); busy++;
      }
    } else if (++c.pt >= PH_LEN) {
      c.pt = 0;
      if (++c.phase > 4) {
        float ox = cosf(c.axis) * c.r * 0.55f, oy = sinf(c.axis) * c.r * 0.55f;
        Cell par = c;
        initCell(cells[i], par.sp, par.x + ox, par.y + oy, &par);
        initCell(cells[ncell++], par.sp, par.x - ox, par.y - oy, &par);
        births++;
        if (cells[i].gen > maxgen) maxgen = cells[i].gen;
        if (sel == par.id) sel = cells[i].id;
        eventf(SP[par.sp].R, SP[par.sp].G, SP[par.sp].B, "%s#%d split", SP[par.sp].name, par.id);
      }
    }
  }
  int k = 0;
  for (int i = 0; i < ncell; i++) if (cells[i].alive) { if (k != i) cells[k] = cells[i]; k++; }
  ncell = k;
}

static void immigrate() {
  int n[3];
  counts(n);
  if (ncell >= MAXC) return;
  if (n[ALGA] == 0) { addCell(ALGA, uni(10, 118), 6); eventf(90, 220, 90, "Alga drifts in"); }
  else if (n[AMOEBA] == 0) { addCell(AMOEBA, frnd() < 0.5f ? 6 : 122, uni(40, 110)); eventf(255, 150, 50, "Amoeba arrives"); }
  else if (n[HUNTER] == 0 && n[ALGA] + n[AMOEBA] >= 7 && frnd() < 0.6f) {
    addCell(HUNTER, frnd() < 0.5f ? 8 : 120, uni(40, 110)); eventf(200, 90, 255, "Hunter arrives");
  }
}

static void step(float ax, float ay) {
  T++;
  float ph = (T % DAY) / (float)DAY;
  float sn = sinf(ph * TWO_PI_F) * 1.3f + 0.45f;
  sun = sn < 0 ? 0 : (sn > 1 ? 1 : sn);
  if (T % DAY == 0) { dayN++; eventf(255, 220, 120, "Day %d dawns", dayN); }
  if (bt > 0) bt--;
  if (T % 3 == 0) fields();
  if (T % 18 == 0) spawn(uni(3, 125), uni(60, 117), GLU);     // nutrient seep from sediment
  if (T % 90 == 0) spawn(uni(3, 125), uni(20, 117), AMI);
  stepParts(ax, ay);
  stepCells(ax, ay);
  feed();
  interact();
  lifecycle();
  if (T % 400 == 0) immigrate();
  if (T % 2500 == 1200 && nphage() == 0 && frnd() < 0.6f) {
    float x = frnd() < 0.5f ? 3 : 125, y = uni(10, 110);
    for (int i = 0; i < 3; i++) spawn(x, y + i * 4, PHAGE, x < 64 ? 1.5f : -1.5f, 0);
    eventf(255, 255, 255, "Phages invade!");
  }
  for (int i = 0; i < 8; i++) if (ghosts[i].ttl) ghosts[i].ttl--;
  if (T % 40 == 0) {
    int n[3];
    counts(n);
    if (nhist == 120) { memmove(hist[0], hist[1], 119 * 4); nhist = 119; }
    hist[nhist][0] = n[0]; hist[nhist][1] = n[1]; hist[nhist][2] = n[2]; hist[nhist][3] = nphage();
    nhist++;
  }
}

// ------------------------------------------------------------------ drawing primitives
static inline float ew(int rx, int ry, int dy) {
  if (dy < -ry || dy > ry) return -1;
  float f = 1.0f - (float)(dy * dy) / (float)(ry * ry);
  return rx * sqrtf(f) + 0.5f;
}
static void fillEllipse(int cx, int cy, int rx, int ry, uint16_t c) {
  if (rx <= 0 || ry <= 0) { cv->drawPixel(cx, cy, c); return; }
  if (rx == ry) { cv->fillCircle(cx, cy, rx, c); return; }
  for (int dy = -ry; dy <= ry; dy++) {
    int w = (int)ew(rx, ry, dy);
    cv->drawFastHLine(cx - w, cy + dy, 2 * w + 1, c);
  }
}
static void drawEllipse(int cx, int cy, int rx, int ry, uint16_t c) {
  if (rx <= 0 || ry <= 0) { cv->drawPixel(cx, cy, c); return; }
  if (rx == ry) { cv->drawCircle(cx, cy, rx, c); return; }
  for (int dy = -ry; dy <= ry; dy++) {
    int wc = (int)ew(rx, ry, dy);
    int wp = (int)ew(rx, ry, dy - 1), wn = (int)ew(rx, ry, dy + 1);
    int inner = min(wp, wn) + 1;
    if (inner > wc) inner = wc;
    if (inner < 0) inner = 0;
    cv->drawFastHLine(cx + inner, cy + dy, wc - inner + 1, c);
    cv->drawFastHLine(cx - wc, cy + dy, wc - inner + 1, c);
  }
}
static void text(int x, int y, const char *s, uint16_t c) {
  cv->setTextColor(c);
  cv->setCursor(x, y);
  cv->print(s);
}

static float DOTX[10], DOTY[10];

static uint16_t atpTint(const Species &S, float atp) {
  float k = (0.45f + 0.55f * (atp / 100.0f)) * 0.45f;
  return rgb(S.R * k, S.G * k, S.B * k);
}

// ------------------------------------------------------------------ dish view
static void drawCellSmall(Cell &c, uint32_t fr) {
  const Species &S = SP[c.sp];
  int x = (int)c.x, y = (int)c.y, r = (int)(c.r + 0.5f);
  uint16_t fill = atpTint(S, c.atp);
  uint16_t edge = (c.starve && (fr & 2)) ? RED : S.edge;
  if (c.phase >= 3) {
    float prog = ((c.phase - 3) * PH_LEN + c.pt) / (2.0f * PH_LEN);
    int ox = (int)(cosf(c.axis) * c.r * 0.5f * prog), oy = (int)(sinf(c.axis) * c.r * 0.5f * prog);
    int rr = max(2, (int)(r * (1 - 0.25f * prog)));
    for (int sx = -1; sx <= 1; sx += 2) {
      cv->fillCircle(x + sx * ox, y + sx * oy, rr, fill);
      cv->drawCircle(x + sx * ox, y + sx * oy, rr, edge);
      cv->drawPixel(x + sx * ox, y + sx * oy, WHITE);
    }
    return;
  }
  if (c.sp == ALGA) {
    cv->fillRect(x - r, y - r, 2 * r + 1, 2 * r + 1, fill);
    cv->drawRect(x - r - 1, y - r - 1, 2 * r + 3, 2 * r + 3, edge);   // cell wall
    cv->drawRect(x - r, y - r, 2 * r + 1, 2 * r + 1, S.dark);
    uint16_t lit = c.photo > 0.004f ? rgb(120, 255, 90) : rgb(60, 170, 60);
    for (int i = 0; i < min((int)c.chloro, 8); i++)
      cv->drawPixel(x + (int)(DOTX[i] * r * 1.5f), y + (int)(DOTY[i] * r * 1.5f), lit);
  } else if (c.sp == AMOEBA) {
    float w = 0.9f * sinf(fr * 0.25f + c.id);
    int rx = max(2, (int)(r + w)), ry = max(2, (int)(r - w));
    fillEllipse(x, y, rx, ry, fill);
    drawEllipse(x, y, rx, ry, edge);
    uint16_t mc = c.resp > 0.002f ? ORA : rgb(140, 80, 30);
    for (int i = 0; i < min((int)c.mito, 8); i++)
      cv->drawPixel(x + (int)(DOTX[i] * r * 1.4f), y + (int)(DOTY[i] * r * 1.4f), mc);
  } else {
    cv->fillCircle(x, y, r, fill);
    cv->drawCircle(x, y, r, edge);
    float a0 = fr * 0.3f;
    for (int i = 0; i < 8; i++) {          // beating cilia
      float a = a0 + i * 0.785f;
      cv->drawPixel(x + (int)(cosf(a) * (r + 2)), y + (int)(sinf(a) * (r + 2)), S.edge);
    }
    if (c.dig) cv->drawCircle(x + 1, y + 1, 2, ORA);
  }
  if (c.phase == 0) {
    cv->drawPixel(x, y, rgb(200, 200, 255));
    cv->drawPixel(x + 1, y, rgb(140, 140, 220));
  } else cv->drawFastHLine(x - 1, y, 3, WHITE);       // condensed chromosomes
  for (int i = 0; i < (int)c.virus; i++) {
    int k = (i + fr) % 10;
    cv->drawPixel(x + (int)(DOTX[k] * r), y + (int)(DOTY[k] * r), WHITE);
  }
}

static void drawWorld(uint32_t fr, bool showSel) {
  int i = 0;
  for (int gy = 0; gy < GH; gy++)
    for (int gx = 0; gx < GW; gx++) cv->fillRect(gx * GS, gy * GS, GS, GS, bgc[i++]);
  for (int g = 0; g < 8; g++)
    if (ghosts[g].ttl && (fr & 1)) cv->drawCircle((int)ghosts[g].x, (int)ghosts[g].y, (int)ghosts[g].r + 1, DIM);
  for (int k = 0; k < npart; k++) {
    int x = (int)parts[k].x, y = (int)parts[k].y;
    if (parts[k].kind == GLU) cv->fillRect(x, y, 2, 2, YEL);
    else if (parts[k].kind == AMI) { cv->drawPixel(x, y, PINK); cv->drawPixel(x + 1, y + 1, PINK); }
    else {
      cv->drawPixel(x, y, WHITE);
      cv->drawPixel(x - 1, y, GREY); cv->drawPixel(x + 1, y, GREY);
      cv->drawPixel(x, y - 1, GREY); cv->drawPixel(x, y + 1, GREY);
    }
  }
  Cell *sc = nullptr;
  for (int k = 0; k < ncell; k++) { drawCellSmall(cells[k], fr); if (cells[k].id == sel) sc = &cells[k]; }
  if (sc && showSel) {
    int r = (int)sc->r + 3, x = (int)sc->x, y = (int)sc->y;
    for (int sx = -1; sx <= 1; sx += 2)
      for (int sy = -1; sy <= 1; sy += 2) {
        cv->drawFastHLine(x + sx * r - (sx > 0 ? 2 : 0), y + sy * r, 3, WHITE);
        cv->drawFastVLine(x + sx * r, y + sy * r - (sy > 0 ? 2 : 0), 3, WHITE);
      }
  }
  // HUD
  cv->fillRect(0, WH, W, H - WH, BLACK);
  int n[3];
  counts(n);
  char b[8];
  int x = 0;
  for (int k = 0; k < 3; k++) {
    cv->fillRect(x, WH + 1, 5, 6, SP[k].col);
    snprintf(b, sizeof(b), "%d", n[k]);
    text(x + 7, WH, b, WHITE);
    x += 26;
  }
  text(x, WH, "+", GREY);
  snprintf(b, sizeof(b), "%d", nphage());
  text(x + 7, WH, b, WHITE);
  if (sun > 0.05f) cv->fillCircle(122, WH + 3, 3, YEL);
  else { cv->fillCircle(122, WH + 3, 3, SKY); cv->fillCircle(124, WH + 2, 2, BLACK); }
  if (bt > 0) { cv->fillRect(0, 0, W, 9, BLACK); text(0, 1, banner, bcol); }
}

// ------------------------------------------------------------------ inside view
static const int CX = 64, CY = 61, R = 46;
static const char *PHASES[] = {"", "Prophase", "Metaphase", "Anaphase", "Telophase"};

struct Pt { uint8_t x, y; };
struct Org { uint8_t x, y; bool vert; };
struct Tour { const char *name, *what; int16_t x, y, w, h; };

struct Layout {
  uint16_t cid = 0;
  Pt golgi, vac; bool hasVac;
  Org mito[8]; uint8_t nmito;
  Org chl[6]; uint8_t nchl;
  Pt lyso[2]; uint8_t nlyso;
  Pt er[64]; uint8_t ner;
  Pt rib[32]; uint8_t nrib;
  Pt frib[12];
  float chans[5];
  Pt headO[48], headI[48];
  Pt chrom[22];
  Pt cyto0[7], cyto1[7];
  Tour tour[14]; uint8_t ntour;
} L;

struct Spark { float x, y, vx, vy; uint8_t life; uint16_t col; };
static Spark sparks[40];
static int nspark = 0;
static bool tourOn = false;
static int tourI = 0, tourT = 0;

static uint32_t lv;
static float lf() { lv = (lv * 1103515245u + 12345u) & 0x7FFFFFFF; return lv / 2147483648.0f; }
static float lu(float a, float b) { return a + (b - a) * lf(); }
static Pt pt(float x, float y) { Pt p; p.x = (uint8_t)clampi((int)x, 0, 127); p.y = (uint8_t)clampi((int)y, 0, 127); return p; }

static void addTour(const char *n, const char *w, int x, int y, int ww, int hh) {
  if (L.ntour < 14) L.tour[L.ntour++] = {n, w, (int16_t)x, (int16_t)y, (int16_t)ww, (int16_t)hh};
}

static void buildLayout(Cell &c) {
  lv = (c.id * 7919u + 13u) & 0x7FFFFFFF;
  L.cid = c.id;
  float ga = lu(0, TWO_PI_F);
  char items[20];
  int n = 0;
  items[n++] = 'g';
  if (c.sp != AMOEBA) items[n++] = 'v';
  int nm = min((int)c.mito, 8), nc = min((int)c.chloro, 6);
  for (int i = 0; i < max(nm, nc); i++) {
    if (i < nc) items[n++] = 'c';
    if (i < nm) items[n++] = 'm';
  }
  items[n++] = 'l';
  L.nmito = L.nchl = L.nlyso = 0; L.hasVac = false;
  for (int i = 0; i < n; i++) {
    float a = ga + i * TWO_PI_F / n + lu(-0.12f, 0.12f);
    float rad = n <= 7 ? 33 : (i % 2 == 0 ? 31 : 36);
    Pt p = pt(CX + cosf(a) * rad, CY + sinf(a) * rad);
    bool v = lf() < 0.5f;
    switch (items[i]) {
      case 'g': L.golgi = p; break;
      case 'v': L.vac = p; L.hasVac = true; break;
      case 'm': L.mito[L.nmito++] = {p.x, p.y, v}; break;
      case 'c': L.chl[L.nchl++] = {p.x, p.y, v}; break;
      default: if (L.nlyso < 2) L.lyso[L.nlyso++] = p;
    }
  }
  L.ner = L.nrib = 0;
  for (int k = 0; k < 3; k++) {
    float a0 = ga + 0.7f + k * 1.9f;
    for (float a = a0; a < a0 + 1.3f; a += 0.16f) {
      if (L.ner < 63) { L.er[L.ner++] = pt(CX + cosf(a) * 19, CY + sinf(a) * 19 * 0.9f);
                        L.er[L.ner++] = pt(CX + cosf(a) * 22, CY + sinf(a) * 22 * 0.9f); }
      if (L.nrib < 32) L.rib[L.nrib++] = pt(CX + cosf(a) * 24, CY + sinf(a) * 24 * 0.9f);
    }
  }
  for (int i = 0; i < 12; i++) { float a = lu(0, TWO_PI_F), d = lu(14, 42); L.frib[i] = pt(CX + cosf(a) * d, CY + sinf(a) * d); }
  for (int i = 0; i < 5; i++) L.chans[i] = ga + 0.4f + i * TWO_PI_F / 5;
  for (int i = 0; i < 48; i++) {
    float a = i * TWO_PI_F / 48;
    L.headO[i] = pt(CX + cosf(a) * (R + 1), CY + sinf(a) * (R + 1));
    L.headI[i] = pt(CX + cosf(a) * (R - 4), CY + sinf(a) * (R - 4));
  }
  for (int i = 0; i < 22; i++) L.chrom[i] = pt(CX + lu(-10, 10), CY + lu(-8, 8));
  for (int i = 0; i < 7; i++) {
    float a = lu(0, TWO_PI_F);
    L.cyto0[i] = pt(CX + cosf(a) * 16, CY + sinf(a) * 14);
    L.cyto1[i] = pt(CX + cosf(a) * (R - 5), CY + sinf(a) * (R - 5));
  }
  L.ntour = 0;
  if (c.sp == ALGA) addTour("Cell wall", "rigid cellulose box", CX - R - 5, CY - R - 5, 2 * R + 11, 2 * R + 11);
  addTour("Cell membrane", "lipid bilayer skin", CX - R - 2, CY - R - 2, 2 * R + 5, 2 * R + 5);
  float a = L.chans[0];
  addTour("Channel protein", "pumps food inside", CX + (int)(cosf(a) * R) - 4, CY + (int)(sinf(a) * R) - 4, 9, 9);
  addTour("Nucleus", "holds the DNA", CX - 17, CY - 15, 35, 31);
  addTour("Nucleolus", "builds ribosomes", CX + 1, CY - 6, 10, 9);
  addTour("Rough ER", "folds new proteins", L.er[0].x - 5, L.er[0].y - 5, 11, 11);
  addTour("Ribosome", "reads RNA->protein", L.frib[0].x - 3, L.frib[0].y - 3, 7, 7);
  addTour("Golgi body", "packs & ships", L.golgi.x - 7, L.golgi.y - 6, 15, 13);
  if (L.nmito) addTour("Mitochondrion", "glucose+O2 -> ATP", L.mito[0].x - 7, L.mito[0].y - 7, 15, 15);
  if (L.nchl) addTour("Chloroplast", "light+CO2->glucose", L.chl[0].x - 8, L.chl[0].y - 8, 17, 17);
  if (L.hasVac) {
    if (c.sp == ALGA) addTour("Vacuole", "stores water", L.vac.x - 10, L.vac.y - 8, 21, 17);
    else addTour("Food vacuole", "digests prey", L.vac.x - 10, L.vac.y - 8, 21, 17);
  }
  if (L.nlyso) addTour("Lysosome", "recycles waste", L.lyso[0].x - 4, L.lyso[0].y - 4, 9, 9);
  addTour("Cytoskeleton", "holds its shape", L.cyto1[0].x - 4, L.cyto1[0].y - 4, 9, 9);
  nspark = 0; tourI = 0; tourT = 0;
}

static void spark(float x, float y, float vx, float vy, uint8_t life, uint16_t col) {
  if (nspark < 40) sparks[nspark++] = {x, y, vx, vy, life, col};
}

static void xmark(int x, int y, int s, uint16_t col) {
  cv->drawLine(x - s, y - s, x + s, y + s, col);
  cv->drawLine(x - s, y + s, x + s, y - s, col);
  cv->drawLine(x - s + 1, y - s, x + s + 1, y + s, col);
}

static void drawNucleus(Cell &c, uint32_t fr) {
  int ph = c.phase;
  float prog = c.pt / (float)PH_LEN;
  uint16_t env = rgb(150, 150, 255), chrom = rgb(230, 120, 255), nuc = rgb(35, 30, 80);
  if (ph == 0) {
    fillEllipse(CX, CY, 16, 14, nuc);
    drawEllipse(CX, CY, 16, 14, env);
    drawEllipse(CX, CY, 14, 12, rgb(90, 90, 180));
    fillEllipse(CX + 6, CY - 2, 4, 3, rgb(90, 40, 120));       // nucleolus
    for (int i = 0; i < 22; i++) if ((i + fr) % 3) cv->drawPixel(L.chrom[i].x, L.chrom[i].y, chrom);
    for (int a = 0; a < 12; a++) {                             // nuclear pores
      float aa = a * 0.5236f;
      cv->drawPixel(CX + (int)(cosf(aa) * 16), CY + (int)(sinf(aa) * 14), BLACK);
    }
    return;
  }
  if (ph == 1) {   // prophase: chromatin condenses, envelope breaks up
    fillEllipse(CX, CY, 16, 14, nuc);
    for (int a = 0; a < 24; a += (prog < 0.5f ? 2 : 4)) {
      float aa = a * 0.2618f;
      cv->drawPixel(CX + (int)(cosf(aa) * 16), CY + (int)(sinf(aa) * 14), env);
    }
    const int8_t d[4][2] = {{-7, -5}, {5, -6}, {-5, 5}, {6, 4}};
    for (int i = 0; i < 4; i++) xmark(CX + d[i][0], CY + d[i][1], 2 + (int)(prog * 2), chrom);
    return;
  }
  int lx = CX - 30, rx = CX + 30;
  cv->fillRect(lx - 1, CY - 1, 3, 3, WHITE);    // centrioles / spindle poles
  cv->fillRect(rx - 1, CY - 1, 3, 3, WHITE);
  uint16_t spc = rgb(90, 90, 110);
  if (ph == 2) {   // metaphase: chromosomes on the plate
    for (int i = 0; i < 4; i++) {
      int y = CY - 12 + i * 8;
      cv->drawLine(lx, CY, CX - 2, y, spc);
      cv->drawLine(rx, CY, CX + 2, y, spc);
      xmark(CX, y, 3, chrom);
    }
    return;
  }
  if (ph == 3) {   // anaphase: sister chromatids pulled apart
    int d = 2 + (int)(prog * 22);
    for (int i = 0; i < 4; i++) {
      int y = CY - 12 + i * 8;
      int yy = CY + (int)((y - CY) * (1 - prog * 0.5f));
      cv->drawLine(lx, CY, CX - d, yy, spc);
      cv->drawLine(rx, CY, CX + d, yy, spc);
      cv->drawLine(CX - d, yy, CX - d - 3, yy - 3, chrom);
      cv->drawLine(CX - d, yy, CX - d - 3, yy + 3, chrom);
      cv->drawLine(CX + d, yy, CX + d + 3, yy - 3, chrom);
      cv->drawLine(CX + d, yy, CX + d + 3, yy + 3, chrom);
    }
    return;
  }
  for (int sx = -1; sx <= 1; sx += 2) {   // telophase: two nuclei form
    int x = CX + sx * 24, rr = 4 + (int)(prog * 6);
    cv->fillCircle(x, CY, rr, nuc);
    cv->drawCircle(x, CY, rr, env);
    for (int i = 0; i < 6; i++)
      cv->drawPixel(x + (int)(cosf(i + fr * 0.1f) * rr * 0.5f), CY + (int)(sinf(i * 1.7f) * rr * 0.5f), chrom);
  }
}

static void bar(int x, int y, float f, uint16_t col) {
  f = clampf(f, 0, 1);
  cv->drawRect(x, y, 40, 5, DIM);
  cv->fillRect(x + 1, y + 1, (int)(38 * f), 3, col);
}

static void drawInside(uint32_t fr) {
  Cell *cp = selected();
  if (!cp) { cv->fillScreen(BLACK); text(20, 56, "All cells dead", WHITE); return; }
  Cell &c = *cp;
  if (L.cid != c.id) buildLayout(c);
  const Species &S = SP[c.sp];
  int gi = clampi((int)c.y >> 3, 0, GH - 1) * GW + clampi((int)c.x >> 3, 0, GW - 1);
  uint16_t water = bgc[gi];
  cv->fillScreen(water);
  // neighbours and particles, scaled into this view
  float k = R / max(c.r, 1.0f);
  for (int i = 0; i < ncell; i++) {
    Cell &o = cells[i];
    if (&o == cp) continue;
    int ox = CX + (int)((o.x - c.x) * k), oy = CY + (int)((o.y - c.y) * k), orr = (int)(o.r * k);
    if (ox > -orr && ox < W + orr && oy > -orr && oy < H + orr) {
      cv->fillCircle(ox, oy, orr, SP[o.sp].dark);
      cv->drawCircle(ox, oy, orr, SP[o.sp].edge);
    }
  }
  for (int i = 0; i < npart; i++) {
    int px = CX + (int)((parts[i].x - c.x) * k), py = CY + (int)((parts[i].y - c.y) * k);
    if (px < 0 || px >= W || py < 0 || py >= H) continue;
    if (parts[i].kind == GLU) cv->fillCircle(px, py, 3, YEL);
    else if (parts[i].kind == AMI) cv->fillCircle(px, py, 2, PINK);
    else { cv->drawCircle(px, py, 3, WHITE); cv->drawFastVLine(px, py + 3, 4, WHITE); }
  }
  // cell wall (algae)
  if (c.sp == ALGA) {
    cv->drawRect(CX - R - 5, CY - R - 5, 2 * R + 11, 2 * R + 11, rgb(70, 120, 40));
    cv->drawRect(CX - R - 4, CY - R - 4, 2 * R + 9, 2 * R + 9, rgb(110, 170, 60));
    cv->drawRect(CX - R - 3, CY - R - 3, 2 * R + 7, 2 * R + 7, rgb(70, 120, 40));
    cv->fillRect(CX - R - 2, CY - R - 2, 2 * R + 5, 2 * R + 5, rgb(18, 40, 20));
  }
  cv->fillCircle(CX, CY, R, atpTint(S, c.atp));        // cytoplasm
  if (c.phase == 4) {                                   // cleavage furrow
    int fur = (int)(R * 0.85f * c.pt / PH_LEN);
    for (int yy = 0; yy < fur; yy++) {
      int w = (fur - yy) / 3 + 1;
      cv->drawFastHLine(CX - w, CY - R + yy, 2 * w, water);
      cv->drawFastHLine(CX - w, CY + R - yy, 2 * w, water);
    }
  }
  uint16_t cs = rgb(60, 60, 75);
  for (int i = 0; i < 7; i++) cv->drawLine(L.cyto0[i].x, L.cyto0[i].y, L.cyto1[i].x, L.cyto1[i].y, cs);
  // membrane: phospholipid bilayer
  cv->drawCircle(CX, CY, R, S.edge);
  cv->drawCircle(CX, CY, R - 3, S.col);
  uint16_t hc = rgb(230, 230, 255);
  for (int i = 0; i < 48; i += (fr & 1) ? 2 : 1) {
    cv->drawPixel(L.headO[i].x, L.headO[i].y, hc);
    cv->drawPixel(L.headI[i].x, L.headI[i].y, hc);
  }
  for (int i = 0; i < 5; i++) {                         // channel proteins
    int x = CX + (int)(cosf(L.chans[i]) * (R - 1)), y = CY + (int)(sinf(L.chans[i]) * (R - 1));
    cv->fillRect(x - 2, y - 2, 5, 5, CYAN);
    cv->drawPixel(x, y, BLACK);
  }
  if (c.ate) {                                          // food coming through a channel
    float a = L.chans[c.id % 5], d = R + 6 - (14 - c.ate) * 1.4f;
    cv->fillCircle(CX + (int)(cosf(a) * d), CY + (int)(sinf(a) * d), 2, YEL);
  }
  if (L.hasVac) {
    if (c.sp == ALGA) { fillEllipse(L.vac.x, L.vac.y, 10, 8, rgb(60, 90, 130)); drawEllipse(L.vac.x, L.vac.y, 10, 8, SKY); }
    else {
      fillEllipse(L.vac.x, L.vac.y, 9, 7, rgb(70, 40, 30));
      drawEllipse(L.vac.x, L.vac.y, 9, 7, ORA);
      for (int i = 0; c.dig && i < 1 + c.dig / 40; i++)
        cv->drawPixel(L.vac.x + (int)(frnd() * 10) - 5, L.vac.y + (int)(frnd() * 8) - 4, ORA);
    }
  }
  uint16_t gcol = rgb(255, 120, 160);                    // Golgi stack
  for (int i = 0; i < 4; i++) { int w = 12 - i * 2; cv->drawFastHLine(L.golgi.x - w / 2, L.golgi.y - 4 + i * 3, w, gcol); }
  uint16_t erc = rgb(110, 140, 230);                     // rough ER + ribosomes
  for (int i = 0; i < L.ner; i++) cv->drawPixel(L.er[i].x, L.er[i].y, erc);
  uint16_t ribc = (c.ribo > 0 && (fr & 1)) ? WHITE : rgb(170, 170, 120);
  for (int i = 0; i < L.nrib; i++) cv->drawPixel(L.rib[i].x, L.rib[i].y, ribc);
  for (int i = 0; i < 12; i++) cv->fillRect(L.frib[i].x, L.frib[i].y, 2, 2, ribc);
  for (int i = 0; i < L.nlyso; i++) {
    cv->fillCircle(L.lyso[i].x, L.lyso[i].y, 3, rgb(150, 60, 200));
    cv->drawCircle(L.lyso[i].x, L.lyso[i].y, 3, rgb(220, 140, 255));
  }
  bool lit = c.resp > 0.002f;                            // mitochondria
  for (int i = 0; i < L.nmito; i++) {
    Org &m = L.mito[i];
    int rx = m.vert ? 3 : 6, ry = m.vert ? 6 : 3;
    fillEllipse(m.x, m.y, rx, ry, rgb(150, 60, 20));
    drawEllipse(m.x, m.y, rx, ry, (lit && (fr & 2)) ? YEL : ORA);
    for (int j = -4; j <= 4; j += 2) {                  // cristae
      if (m.vert) cv->drawFastHLine(m.x - 1 + ((j & 2) >> 1), m.y + j, 2, ORA);
      else cv->drawFastVLine(m.x + j, m.y - 1 + ((j & 2) >> 1), 2, ORA);
    }
    if (frnd() < c.resp * 70) { float a = frnd() * TWO_PI_F; spark(m.x, m.y, cosf(a) * 1.2f, sinf(a) * 1.2f, 14, YEL); }
  }
  for (int i = 0; i < L.nchl; i++) {                    // chloroplasts
    Org &q = L.chl[i];
    int rx = q.vert ? 4 : 7, ry = q.vert ? 7 : 4;
    fillEllipse(q.x, q.y, rx, ry, rgb(20, 110, 30));
    drawEllipse(q.x, q.y, rx, ry, c.photo > 0.004f ? rgb(120, 255, 100) : rgb(60, 160, 60));
    for (int j = -3; j <= 3; j += 3) {                  // thylakoid stacks
      if (q.vert) cv->drawFastHLine(q.x - 2, q.y + j, 4, rgb(10, 60, 15));
      else cv->drawFastVLine(q.x + j, q.y - 2, 4, rgb(10, 60, 15));
    }
    if (frnd() < c.photo * 60) spark(q.x, q.y, frnd() - 0.5f, -0.8f - frnd() * 0.5f, 22, SKY);   // O2 bubble
  }
  if (frnd() < c.gly * 40) {                            // glycolysis in cytoplasm
    float a = frnd() * TWO_PI_F, d = 12 + frnd() * 26;
    spark(CX + cosf(a) * d, CY + sinf(a) * d, 0, 0, 10, rgb(255, 200, 80));
  }
  if (c.ribo > 0 && frnd() < 0.08f) {                   // vesicles Golgi -> membrane
    float dx = L.golgi.x - CX, dy = L.golgi.y - CY, d = sqrtf(dx * dx + dy * dy);
    if (d < 1) d = 1;
    spark(L.golgi.x, L.golgi.y, dx / d * 0.7f, dy / d * 0.7f, 22, gcol);
  }
  for (int i = 0; i < min(12, (int)(c.glu * 2.5f)); i++) {   // stored glucose
    float a = frnd() * TWO_PI_F, d = 14 + frnd() * 26;
    cv->drawPixel(CX + (int)(cosf(a) * d), CY + (int)(sinf(a) * d), YEL);
  }
  drawNucleus(c, fr);
  for (int i = 0; i < (int)c.virus; i++) {               // phages inside
    float a = i * 1.1f + fr * 0.05f;
    int x = CX + (int)(cosf(a) * 26), y = CY + (int)(sinf(a) * 22);
    cv->drawCircle(x, y, 3, WHITE);
    cv->drawFastVLine(x, y + 3, 3, WHITE);
  }
  int k2 = 0;
  for (int i = 0; i < nspark; i++) {
    Spark &p = sparks[i];
    p.x += p.vx; p.y += p.vy;
    if (--p.life > 0) {
      cv->drawPixel((int)p.x, (int)p.y, p.col);
      cv->drawPixel((int)p.x + 1, (int)p.y, p.col);
      sparks[k2++] = p;
    }
  }
  nspark = k2;
  // title / status
  char title[24];
  snprintf(title, sizeof(title), "#%d %s gen %d", c.id, S.name, c.gen);
  uint16_t tcol = S.col;
  const char *status = nullptr;
  uint16_t scol = WHITE;
  if (tourOn && L.ntour) {
    if (++tourT > 50) { tourT = 0; tourI = (tourI + 1) % L.ntour; }
    Tour &t = L.tour[tourI % L.ntour];
    if (fr & 4) cv->drawRect(t.x, t.y, t.w, t.h, WHITE);
    strncpy(title, t.name, sizeof(title) - 1);
    tcol = WHITE;
    status = t.what;
  }
  cv->fillRect(0, 0, W, 9, BLACK);
  text(0, 1, title, tcol);
  cv->fillRect(0, 109, W, 19, BLACK);
  bar(1, 111, c.atp / 100.0f, YEL);
  bar(44, 111, c.glu / 6.0f, ORA);
  bar(87, 111, c.prot - 1.0f, CYAN);
  char sb[24];
  if (!status) {
    if (c.starve) { status = "Starving!"; scol = RED; }
    else if (c.virus > 0) { status = "Phage infected"; scol = WHITE; }
    else if (c.phase) { snprintf(sb, sizeof(sb), "Mitosis: %s", PHASES[c.phase]); status = sb; scol = CYAN; }
    else if (c.photo > c.gly * 0.5f && c.photo > 0.002f) { status = "Photosynthesis"; scol = rgb(120, 255, 100); }
    else if (c.dig) { status = "Digesting prey"; scol = ORA; }
    else if (c.autoph) { status = "Autophagy"; scol = rgb(255, 120, 60); }
    else if (c.gly > 0 && c.resp > c.gly * 0.6f) { status = "Aerobic respiration"; scol = YEL; }
    else if (c.gly > 0) { status = "Fermenting (no O2)"; scol = rgb(255, 120, 60); }
    else { status = "Resting"; scol = GREY; }
  }
  text(0, 119, status, scol);
}

// ------------------------------------------------------------------ stats view
static void drawStats() {
  cv->fillScreen(BLACK);
  text(0, 0, "Population", WHITE);
  const int gy0 = 10, gh = 50;
  cv->drawRect(0, gy0, W, gh + 2, DIM);
  if (nhist > 1) {
    int top = 4;
    for (int i = 0; i < nhist; i++) for (int k = 0; k < 4; k++) if (hist[i][k] > top) top = hist[i][k];
    uint16_t cols[4] = {SP[0].col, SP[1].col, SP[2].col, GREY};
    const int order[4] = {3, 0, 1, 2};
    float stp = (W - 2) / 119.0f;
    for (int oi = 0; oi < 4; oi++) {
      int k = order[oi];
      int px = 1, py = gy0 + gh - hist[0][k] * gh / top;
      for (int i = 1; i < nhist; i++) {
        int x = 1 + (int)(i * stp), y = gy0 + gh - hist[i][k] * gh / top;
        cv->drawLine(px, py, x, y, cols[k]);
        px = x; py = y;
      }
    }
    char b[6];
    snprintf(b, sizeof(b), "%d", top);
    text(W - 6 * strlen(b) - 1, gy0 + 2, b, DIM);
  }
  float so = 0, sc = 0;
  for (int i = 0; i < NG; i++) { so += O[i]; sc += C[i]; }
  char b[28];
  int y = gy0 + gh + 5;
  snprintf(b, sizeof(b), "O2 %d%%  CO2 %d%%", (int)(so / NG * 100), (int)(sc / NG * 100));
  text(0, y, b, SKY);
  snprintf(b, sizeof(b), "Day %d  %s", dayN, sun > 0.05f ? "sunlight" : "night");
  text(0, y + 9, b, YEL);
  snprintf(b, sizeof(b), "Born %d Died %d gen%d", births, deaths, maxgen);
  text(0, y + 18, b, WHITE);
  int yy = y + 28;
  for (int i = max(0, nlog - 3); i < nlog; i++) { text(0, yy, logm[i], logc[i]); yy += 9; }
}

// ------------------------------------------------------------------ main
static int view = 0;
static bool autoCycle = true, paused = false;
static uint32_t viewStart = 0, frameN = 0;
static const uint32_t VIEW_MS[3] = {40000, 24000, 9000};

static void setView(int v) {
  view = v;
  viewStart = millis();
  if (view == 1) {
    // pick an interesting cell: dividing, infected, or a random one
    Cell *pick = nullptr;
    for (int i = 0; i < ncell; i++) if (cells[i].phase || cells[i].virus > 0) { pick = &cells[i]; break; }
    if (!pick && ncell) pick = &cells[xr() % ncell];
    if (pick) sel = pick->id;
    tourOn = (xr() & 1);
    tourI = 0; tourT = 0;
  }
}

static void help() {
  Serial.println(F("\nCell Life commands: v=next view f=food n=next cell s=stir t=tour a=auto-cycle p=pause"));
}

void setup() {
  WiFi.mode(WIFI_OFF);
  WiFi.forceSleepBegin();
  Serial.begin(115200);
  delay(50);
  rs ^= ESP.getChipId() ^ (micros() << 8) ^ RANDOM_REG32;
  GREY = rgb(120, 120, 130); DIM = rgb(45, 45, 60); YEL = rgb(255, 230, 40); ORA = rgb(255, 140, 30);
  PINK = rgb(255, 110, 200); CYAN = rgb(80, 220, 255); RED = rgb(255, 50, 40); SKY = rgb(150, 210, 255);
  for (int i = 0; i < 10; i++) {
    float m = 0.35f + 0.2f * (i % 2);
    DOTX[i] = cosf(i * 2.4f) * m;
    DOTY[i] = sinf(i * 2.4f) * m;
  }
  tft.initR(INITR_144GREENTAB);
  tft.setSPISpeed(40000000);
  tft.setRotation(0);
  tft.fillScreen(ST77XX_BLACK);
  cv = new GFXcanvas16(W, H);
  if (!cv || !cv->getBuffer()) {
    tft.setCursor(0, 0); tft.print("no RAM for canvas");
    Serial.println("canvas alloc failed");
    while (1) delay(1000);
  }
  cv->setTextWrap(false);
  simInit();
  setView(0);
  help();
  Serial.printf("free heap %u\n", ESP.getFreeHeap());
}

void loop() {
  uint32_t t0 = millis();
  frameN++;
  while (Serial.available()) {
    char ch = Serial.read();
    switch (ch) {
      case 'v': setView((view + 1) % 3); break;
      case 'f': dropFood(); break;
      case 'n': nextSel(); viewStart = millis(); break;
      case 's': stir(); break;
      case 't': tourOn = !tourOn; tourT = 0; break;
      case 'a': autoCycle = !autoCycle; Serial.printf("auto-cycle %s\n", autoCycle ? "on" : "off"); break;
      case 'p': paused = !paused; break;
      case '?': help(); break;
    }
  }
  if (autoCycle && millis() - viewStart > VIEW_MS[view]) setView((view + 1) % 3);
  if (!paused) step(0, 0);
  // gentle weather: rare spontaneous events keep things moving without buttons
  if (!paused && T % 6000 == 3000 && frnd() < 0.5f) dropFood();

  if (view == 0) drawWorld(frameN, millis() - viewStart < 3000 || paused);
  else if (view == 1) drawInside(frameN);
  else drawStats();
  if (paused) { cv->fillRect(46, 0, 36, 9, BLACK); text(48, 1, "PAUSE", WHITE); }
  tft.drawRGBBitmap(0, 0, cv->getBuffer(), W, H);

  static uint32_t lastRep = 0, frames = 0;
  frames++;
  if (millis() - lastRep > 10000) {
    int n[3];
    counts(n);
    Serial.printf("t=%lu day=%d alga=%d amoeba=%d hunter=%d phage=%d parts=%d fps=%.1f heap=%u view=%d\n",
                  (unsigned long)T, dayN, n[0], n[1], n[2], nphage(), npart,
                  frames * 1000.0f / (millis() - lastRep), ESP.getFreeHeap(), view);
    lastRep = millis();
    frames = 0;
  }
  uint32_t dt = millis() - t0;
  if (dt < 60) delay(60 - dt);
  else yield();
}
