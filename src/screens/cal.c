/* Calendar: a month as a grid, each day with the posters of what comes out that day (the episodes of your series, a
   saved film's release, the next film of a collection you watched), and beside it the list of the day picked.
   Left / Right a day, Up / Down a week (Up from the first week: the top bar), CH+ / CH- a month; OK on a day goes into
   its list, OK there opens the title, Left or Back comes out of it. Today is ringed in the accent. (core/calendar.h) */
#include "screens/cal.h"
#include "core/calendar.h"
#include "core/keys.h"
#include "core/i18n.h"
#include "core/hit.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/widgets.h"
#include "ui/img.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <math.h>

#define GX 48.0f
#define GY 262.0f
#define GW 1170.0f
#define GAP 10.0f
#define PX 1262.0f
#define PW (SB_W - 48 - PX)
#define LY 330.0f
#define RH 142.0f
#define LROWS 5

static struct { int vy, vm, sy, sm, sd, mode, li, top; unsigned ver; int first[32], cnt[32], total; Nudge nudge; Timer1 fade; Item it; } C;

/* ---- days ---- */
static int dim(int y, int m) { static const int d[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 }; return m == 2 && ((y % 4 == 0 && y % 100) || y % 400 == 0) ? 29 : d[m - 1]; }
static int wday(int y, int m, int d) { struct tm t; memset(&t, 0, sizeof t); t.tm_year = y - 1900; t.tm_mon = m - 1; t.tm_mday = d; t.tm_hour = 12; time_t x = timegm(&t); struct tm g; gmtime_r(&x, &g); return g.tm_wday; } /* 0 Sunday */
static int mon_first(void) { return strncmp(i18n_lang(), "en", 2) != 0; } /* the week from Monday, from Sunday in English */
static int col_of(int wd) { return mon_first() ? (wd + 6) % 7 : wd; }
static void today(int *y, int *m, int *d) { time_t n = time(NULL); struct tm t; localtime_r(&n, &t); *y = t.tm_year + 1900; *m = t.tm_mon + 1; *d = t.tm_mday; }
static int days_from_today(int y, int m, int d) { int ty, tm_, td; today(&ty, &tm_, &td); struct tm a, b; memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
  a.tm_year = ty - 1900; a.tm_mon = tm_ - 1; a.tm_mday = td; a.tm_hour = 12; b.tm_year = y - 1900; b.tm_mon = m - 1; b.tm_mday = d; b.tm_hour = 12; return (int)((timegm(&b) - timegm(&a)) / 86400); }
static int rows_of(int y, int m) { int lead = col_of(wday(y, m, 1)); return (lead + dim(y, m) + 6) / 7; }
static const char *MONTHS[12] = { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December" };
static const char *WDAYS[7] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
static void cap1(char *s) { if (*s >= 'a' && *s <= 'z') *s -= 32; } /* "diciembre" -> "Diciembre" (a title) */
static void short3(const char *s, char *o, size_t cap) { size_t i = 0; int cp = 0; while (s[i] && cp < 3 && i + 1 < cap) { i++; while (((unsigned char)s[i] & 0xC0) == 0x80 && i + 1 < cap) i++; cp++; } snprintf(o, cap, "%.*s", (int)i, s); cap1(o); } /* three letters, whole characters */
static void fill3(char *o, size_t cap, const char *fmt, const char *a, const char *b, const char *c) { /* {a} {b} {c} put in */
  size_t n = 0; for (const char *p = fmt; *p && n + 1 < cap;) { const char *v = NULL; if (!strncmp(p, "{w}", 3)) v = a; else if (!strncmp(p, "{d}", 3)) v = b; else if (!strncmp(p, "{m}", 3)) v = c; else if (!strncmp(p, "{y}", 3)) v = b;
    if (v) { n += (size_t)snprintf(o + n, cap - n, "%s", v); if (n >= cap) n = cap - 1; p += 3; } else o[n++] = *p++; } o[n] = 0; }

/* ---- the month's index into the entries (they come by day) ---- */
static void index_month(void) {
  memset(C.first, 0, sizeof C.first); memset(C.cnt, 0, sizeof C.cnt); C.total = 0; const CalEnt *e; int n = cal_entries(&e);
  int lo = C.vy * 10000 + C.vm * 100, hi = lo + 32;
  for (int i = 0; i < n; i++) { if (e[i].ymd <= lo || e[i].ymd >= hi) continue; int d = e[i].ymd % 100; if (!C.cnt[d]) C.first[d] = i; C.cnt[d]++; C.total++; }
  C.ver = cal_version();
}
static const CalEnt *day_ent(int d, int k) { const CalEnt *e; int n = cal_entries(&e); int i = C.first[d] + k; return d >= 1 && d <= 31 && k < C.cnt[d] && i < n ? &e[i] : NULL; }
static void show_month(int y, int m) { if (y == C.vy && m == C.vm) return; C.vy = y; C.vm = m; index_month(); timer_start(&C.fade, 0.25f); }
static void select_day(int y, int m, int d) { C.sy = y; C.sm = m; C.sd = d; show_month(y, m); C.li = 0; C.top = 0; }
static void move_days(int delta) {
  struct tm t; memset(&t, 0, sizeof t); t.tm_year = C.sy - 1900; t.tm_mon = C.sm - 1; t.tm_mday = C.sd + delta; t.tm_hour = 12; time_t x = timegm(&t); struct tm g; gmtime_r(&x, &g);
  select_day(g.tm_year + 1900, g.tm_mon + 1, g.tm_mday);
}
static void move_month(int dir) { int y = C.sy, m = C.sm + dir; if (m < 1) { m = 12; y--; } else if (m > 12) { m = 1; y++; } int d = C.sd > dim(y, m) ? dim(y, m) : C.sd; select_day(y, m, d); }

static void enter(const void *pp) {
  (void)pp; int y, m, d; today(&y, &m, &d); C.vy = C.vm = 0; C.mode = 0; select_day(y, m, d); cal_start(); index_month(); timer_start(&C.fade, 0.3f);
}
static const CalEnt *sel_ent(void) { return C.mode == 1 ? day_ent(C.sd, C.li) : NULL; }
static const Item *to_item(const CalEnt *e) {
  memset(&C.it, 0, sizeof C.it); snprintf(C.it.id, sizeof C.it.id, "%s", e->id); snprintf(C.it.type, sizeof C.it.type, "%s", e->type); snprintf(C.it.name, sizeof C.it.name, "%s", e->name);
  snprintf(C.it.poster, sizeof C.it.poster, "%s", e->poster); if (e->kind == CAL_EP) snprintf(C.it.videoId, sizeof C.it.videoId, "%s", e->videoId); return &C.it; }
static const Item *focused(void) { const CalEnt *e = sel_ent(); return e && strncmp(e->id, "tmdb:", 5) && !topNav.active ? to_item(e) : NULL; } /* (a film known only by TMDB: nothing to open yet) */
static void open_it(const Item *it) { if (!strncmp(it->id, "tmdb:", 5)) return; DetailParams p; memset(&p, 0, sizeof p); p.it = *it; app_go(SCR_DETAIL, &p, 0); }
static int key(int k) {
  if (C.mode == 1) {
    int n = C.cnt[C.sd]; int i0 = C.li;
    if (k == K_UP) { if (C.li > 0) C.li--; }
    else if (k == K_DOWN) { if (C.li + 1 < n) C.li++; }
    else if (k == K_LEFT || k == K_BACK) { C.mode = 0; return 1; }
    else if (k == K_OK) { const Item *it = focused(); if (it) open_it(it); return 1; }
    if (C.li == i0 && k != K_CH_UP && k != K_CH_DOWN) nudge_start(&C.nudge, k);
    if (C.li < C.top) C.top = C.li; if (C.li >= C.top + LROWS) C.top = C.li - LROWS + 1;
    return 1;
  }
  int row = (col_of(wday(C.sy, C.sm, 1)) + C.sd - 1) / 7;
  if (k == K_LEFT) move_days(-1);
  else if (k == K_RIGHT) move_days(1);
  else if (k == K_UP) { if (row == 0) { topnav_focus(); return 1; } move_days(-7); }
  else if (k == K_DOWN) move_days(7);
  else if (k == K_CH_UP) move_month(1);
  else if (k == K_CH_DOWN) move_month(-1);
  else if (k == K_OK) { if (C.cnt[C.sd]) { C.mode = 1; C.li = 0; C.top = 0; } else nudge_start(&C.nudge, K_RIGHT); }
  else if (k == K_BACK) return 0;
  return 1;
}
static void tick(float dt) {
  cal_tick(); if (C.ver != cal_version()) { index_month(); if (C.mode == 1 && C.li >= C.cnt[C.sd]) { C.li = 0; C.top = 0; if (!C.cnt[C.sd]) C.mode = 0; } }
  nudge_tick(&C.nudge, dt); timer_tick(&C.fade, dt);
}
static void cell_rect(int d, float *x, float *y, float *w, float *h) {
  int rows = rows_of(C.vy, C.vm), lead = col_of(wday(C.vy, C.vm, 1)), i = lead + d - 1, col = i % 7, row = i / 7;
  float cw = (GW - 6 * GAP) / 7, ch = (SB_H - 40 - GY - (rows - 1) * GAP) / rows; if (ch > 150) ch = 150;
  *x = GX + col * (cw + GAP); *y = GY + row * (ch + GAP); *w = cw; *h = ch; }
static int origin(float *x, float *y) { if (topNav.active) return 0; if (C.mode == 1) { *x = PX + 50; *y = LY + (C.li - C.top) * RH + 63; return 1; } float cx, cy, w, h; cell_rect(C.sd, &cx, &cy, &w, &h); *x = cx + w / 2; *y = cy + h / 2; return 1; }
static const char *poster_of(const CalEnt *e, char *buf, size_t cap) { if (e->poster[0]) return e->poster; if (!strncmp(e->id, "tt", 2)) { snprintf(buf, cap, "https://images.metahub.space/poster/small/%s/img", e->id); return buf; } return ""; }
static void poster(const CalEnt *e, float x, float y, float w, float h, float r, int dw, int dh) {
  char b[200]; const char *u = poster_of(e, b, sizeof b); GLuint t = *u ? img_get(u, dw, dh, NULL) : 0;
  gfx_shadow(x, y + 4, w, h, r, 12, BLACK_A(110));
  if (t) gfx_image(t, x, y, w, h, r, 0xffffffffu, 0, 0, 1, 1);
  else { gfx_rrect(x, y, w, h, r, RGBA(44, 42, 58, 255)); text_draw(e->name, x + w / 2, y + h / 2 - 12, 15, 700, WHITE_A(170), 0, w - 8, ALIGN_CENTER); }
}
/* the pointer */
static void day_focus(int d, int b) { (void)b; topNav.active = 0; if (d != C.sd || C.mode) { C.mode = 0; select_day(C.vy, C.vm, d); } }
static void day_act(int d, int b) { day_focus(d, b); key(K_OK); }
static void row_focus(int i, int b) { (void)b; topNav.active = 0; C.mode = 1; C.li = i; }
static void row_act(int i, int b) { row_focus(i, b); key(K_OK); }
static void arrow_focus(int dir, int b) { (void)dir; (void)b; }
static void arrow_act(int dir, int b) { (void)b; topNav.active = 0; C.mode = 0; move_month(dir); }
static void draw(void) {
  int rtl = 0; /* (laid out left to right in every language: the grid and its list side by side) */ float fa = C.fade.on ? 1 - powf(1 - timer_x(&C.fade), 2) : 1;
  /* the month, its count, the arrows */
  char mn[64], ys[8], ttl[96]; snprintf(mn, sizeof mn, "%s", T(MONTHS[C.vm - 1])); cap1(mn); snprintf(ys, sizeof ys, "%d", C.vy); fill3(ttl, sizeof ttl, T("{m} {y}"), "", ys, mn);
  float tx = rtl ? SB_W - 48 : 48; text_draw(ttl, tx, 120, 44, 800, WHITE_A(255), -0.8f, 900, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
  { char n[16], s[160]; snprintf(n, sizeof n, "%d", C.total); snprintf(s, sizeof s, "%s  \xc2\xb7  %s", C.total ? T1(C.total == 1 ? "{n} release this month" : "{n} releases this month", "n", n) : (cal_busy() ? T("Looking for release dates\xe2\x80\xa6") : T("Nothing out this month")), T("CH+ / CH\xe2\x88\x92 change the month"));
    text_draw(s, tx, 120 + 58, 24, 600, WHITE_A(170), 0, 1100, rtl ? ALIGN_RIGHT : ALIGN_LEFT); }
  { float w = text_width(ttl, 44, 800, -0.8f), ax = rtl ? SB_W - 48 - w - 120 : 48 + w + 30, ay = 124; /* < > for the pointer */
    for (int i = 0; i < 2; i++) { float bx = ax + i * 50; gfx_rrect(bx, ay, 40, 40, 20, WHITE_A(22)); text_draw(i == 0 ? "\xe2\x80\xb9" : "\xe2\x80\xba", bx + 20, ay + 1, 30, 700, WHITE_A(220), 0, 0, ALIGN_CENTER);
      hit_add(bx, ay, 40, 40, arrow_focus, arrow_act, (i == 0) != rtl ? -1 : 1, 0); } }
  gfx_opacity_push(fa); gfx_offset_push(nudge_x(&C.nudge), nudge_y(&C.nudge));
  /* the weekdays */
  { float cw = (GW - 6 * GAP) / 7; for (int c = 0; c < 7; c++) { int wd = mon_first() ? (c + 1) % 7 : c; char s3[16]; short3(T(WDAYS[wd]), s3, sizeof s3); int cc = rtl ? 6 - c : c;
      text_draw(s3, GX + cc * (cw + GAP) + cw / 2, GY - 40, 22, 700, WHITE_A(wd == 0 || wd == 6 ? 140 : 190), 0.5f, cw, ALIGN_CENTER); } }
  int ty, tmn, td; today(&ty, &tmn, &td); int nd = dim(C.vy, C.vm), gridF = !topNav.active && C.mode == 0;
  for (int d = 1; d <= nd; d++) {
    float x, y, w, h; cell_rect(d, &x, &y, &w, &h); int sel = d == C.sd, isToday = C.vy == ty && C.vm == tmn && d == td, n = C.cnt[d], past = days_from_today(C.vy, C.vm, d) < 0;
    gfx_rrect(x, y, w, h, 14, WHITE_A(sel && gridF ? 40 : n ? 18 : 9));
    char ds[4]; snprintf(ds, sizeof ds, "%d", d);
    if (isToday) { gfx_circle(x + 26, y + 24, 18, ACC | 0xff000000u); text_draw(ds, x + 26, y + 24 - text_line_height(22) / 2, 22, 800, WHITE_A(255), 0, 0, ALIGN_CENTER); }
    else text_draw(ds, x + 12, y + 10, 22, n ? 700 : 500, WHITE_A(past ? 110 : n ? 235 : 160), 0, 0, ALIGN_LEFT);
    if (n) { /* up to three posters, fanned from the left, the first on top */
      float ph = h - 46, pw = ph * 2 / 3; if (ph < 30) ph = 30; int m = n > 3 ? 3 : n; float off = m > 1 ? (w - 16 - pw) / (m - 1) : 0; if (off > pw * 0.8f) off = pw * 0.8f;
      if (past) gfx_opacity_push(0.6f);
      for (int k = m - 1; k >= 0; k--) { const CalEnt *e = day_ent(d, k); if (e) poster(e, x + 8 + k * off, y + h - 8 - ph, pw, ph, 6, 100, 150); }
      if (past) gfx_opacity_pop();
      if (n > 3) { char pn[8]; snprintf(pn, sizeof pn, "+%d", n - 3); float bw = text_width(pn, 18, 800, 0) + 18; gfx_rrect(x + w - 8 - bw, y + 8, bw, 28, 14, ACC2 | 0xff000000u); text_draw(pn, x + w - 8 - bw / 2, y + 8 + (28 - text_line_height(18)) / 2, 18, 800, WHITE_A(255), 0, 0, ALIGN_CENTER); } }
    if (isToday) gfx_ring(x, y, w, h, 14, 2, ACC | 0xff000000u);
    if (sel) gfx_ring(x - 3, y - 3, w + 6, h + 6, 17, gridF ? 3 : 2, WHITE_A(gridF ? 255 : 110));
    hit_add(x, y, w, h, day_focus, day_act, d, 0);
  }
  gfx_offset_pop(); gfx_opacity_pop();
  /* the day picked: its date, how far, its list */
  { char dn[16], wd[64], mo[64], hd[160]; snprintf(dn, sizeof dn, "%d", C.sd); snprintf(wd, sizeof wd, "%s", T(WDAYS[wday(C.sy, C.sm, C.sd)])); cap1(wd); snprintf(mo, sizeof mo, "%s", T(MONTHS[C.sm - 1]));
    fill3(hd, sizeof hd, T("{w}, {m} {d}"), wd, dn, mo); float hx = rtl ? 48 + PW : PX;
    text_draw(hd, hx, GY - 46, 34, 800, WHITE_A(255), -0.4f, PW, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
    int dd = days_from_today(C.sy, C.sm, C.sd); char nn[12], rel[64]; snprintf(nn, sizeof nn, "%d", dd < 0 ? -dd : dd);
    snprintf(rel, sizeof rel, "%s", dd == 0 ? T("Today") : dd == 1 ? T("Tomorrow") : dd == -1 ? T("Yesterday") : dd > 0 ? T1("In {n} days", "n", nn) : T1("{n} days ago", "n", nn));
    text_draw(rel, hx, GY + 2, 24, 700, col_mix(ACC2 | 0xff000000u, 0xffffffffu, 0.5f), 0, PW, rtl ? ALIGN_RIGHT : ALIGN_LEFT); }
  int n = C.cnt[C.sd], listF = !topNav.active && C.mode == 1; float lx = rtl ? 48 : PX;
  if (!n) text_draw(cal_busy() && !C.total ? T("Looking for release dates\xe2\x80\xa6") : T("Nothing comes out this day."), rtl ? 48 + PW : PX, LY + 10, 26, 500, WHITE_A(160), 0, PW, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
  gfx_clip_push(lx - 12, LY - 12, PW + 24, LROWS * RH + 12);
  if (listF) gfx_offset_push(nudge_x(&C.nudge), nudge_y(&C.nudge));
  for (int i = C.top; i < n && i < C.top + LROWS; i++) {
    const CalEnt *e = day_ent(C.sd, i); if (!e) break; float ry = LY + (i - C.top) * RH; int f = listF && i == C.li;
    if (f) { gfx_rrect(lx - 10, ry - 8, PW + 20, RH - 6, 18, WHITE_A(30)); gfx_ring(lx - 10, ry - 8, PW + 20, RH - 6, 18, 2.5f, ACC2 | 0xff000000u); }
    float pw = 82, ph = 123, px = rtl ? lx + PW - pw : lx, tx2 = rtl ? lx + PW - pw - 20 : lx + pw + 20; int al = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
    poster(e, px, ry, pw, ph, 8, 120, 180);
    const char *tag = e->kind == CAL_FILM ? T("Film release") : e->kind == CAL_NEXT ? T("Next of a collection") : e->s == 1 && e->e == 1 ? T("Series premiere") : e->e == 1 ? T("Season premiere") : NULL;
    float yy = ry + 6;
    if (tag) { float tw = text_width(tag, 17, 800, 0.3f) + 20, tgx = rtl ? tx2 - tw : tx2; gfx_rrect(tgx, yy, tw, 28, 14, col_alpha(ACC | 0xff000000u, e->e == 1 || e->kind != CAL_EP ? 0.9f : 0.5f)); text_draw(tag, tgx + tw / 2, yy + (28 - text_line_height(17)) / 2, 17, 800, WHITE_A(255), 0.3f, 0, ALIGN_CENTER); yy += 36; }
    text_draw(e->name, tx2, yy, 28, 800, WHITE_A(255), -0.2f, PW - pw - 24, al);
    text_draw(e->sub, tx2, yy + 38, 22, 500, WHITE_A(190), 0, PW - pw - 24, al);
    hit_add(lx - 10, ry - 8, PW + 20, RH - 6, row_focus, row_act, i, 0);
  }
  if (listF) gfx_offset_pop();
  gfx_clip_pop();
  if (n > C.top + LROWS) { char more[32], m2[12]; snprintf(m2, sizeof m2, "%d", n - C.top - LROWS); snprintf(more, sizeof more, "%s", T1("{n} more", "n", m2)); text_draw(more, rtl ? 48 + PW : PX, LY + LROWS * RH + 4, 22, 700, WHITE_A(150), 0, PW, rtl ? ALIGN_RIGHT : ALIGN_LEFT); }
}
Screen calScreen = { enter, NULL, key, tick, draw, focused, open_it, NULL, origin };
