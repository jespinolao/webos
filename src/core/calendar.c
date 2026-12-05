#include "core/calendar.h"
#include "core/addons.h"
#include "core/net.h"
#include "core/store.h"
#include "core/json.h"
#include "core/coll.h"
#include "core/tmdb.h"
#include "core/i18n.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <strings.h>
#include <time.h>
#include <SDL2/SDL.h>

#define EVERY (6 * 3600.0)       /* the episodes asked again, as Upcoming's */
#define BATCH 100                /* ids in one catalog request */
#define MAXSER 300               /* series asked about: the Library's first, then the ones watched before */
#define MAXSAGA 200              /* watched films looked at for a collection */
#define BACK_DAYS 62             /* the window kept: two months back ... */
#define AHEAD_DAYS 400           /* ... a year and a bit ahead */
#define INFLIGHT 4               /* film dates asked at once */

static double iso_time(const char *s) { /* "2026-11-02T10:00:00.000Z" or "2026-11-02" -> seconds (UTC); 0 when it isn't one */
  if (!s || !*s) return 0; struct tm tm; memset(&tm, 0, sizeof tm);
  if (sscanf(s, "%d-%d-%dT%d:%d:%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour, &tm.tm_min, &tm.tm_sec) < 3 || tm.tm_year < 1900) return 0;
  tm.tm_year -= 1900; tm.tm_mon--; return (double)timegm(&tm);
}
static int ymd_of(double t) { time_t x = (time_t)t; struct tm g; gmtime_r(&x, &g); return (g.tm_year + 1900) * 10000 + (g.tm_mon + 1) * 100 + g.tm_mday; } /* the day it says (the addons' dates are days) */
static int in_window(double r) { double now = (double)time(NULL); return r > 0 && r >= now - BACK_DAYS * 86400.0 && r <= now + AHEAD_DAYS * 86400.0; }
static double now_s(void) { return SDL_GetTicks() / 1000.0; }

typedef struct { CalEnt *v; int n, cap; } Arr;
static CalEnt *arr_add(Arr *a) {
  if (a->n == a->cap) { int nc = a->cap ? a->cap * 2 : 64; CalEnt *p = realloc(a->v, (size_t)nc * sizeof *p); if (!p) return NULL; a->v = p; a->cap = nc; }
  CalEnt *e = &a->v[a->n++]; memset(e, 0, sizeof *e); return e;
}
static Arr SE, FE, GE, ALL; static unsigned ver, allHash, srcHash; static int seChanged;

/* ---- release dates kept on this device: "tt123" (Cinemeta) or "tmdb:456" (TMDB) -> [when, asked at] ---- */
static cJSON *datesJ; static int datesDirty; static double datesSaveAt;
static cJSON *dates(void) {
  if (datesJ) return datesJ; size_t n = 0; unsigned char *b = cache_read("calDates", 400L * 86400, &n);
  if (b) { char *s = malloc(n + 1); if (s) { memcpy(s, b, n); s[n] = 0; datesJ = cJSON_Parse(s); free(s); } free(b); }
  if (!cJSON_IsObject(datesJ)) { cJSON_Delete(datesJ); datesJ = cJSON_CreateObject(); }
  return datesJ;
}
static void date_put(const char *k, double r) {
  cJSON *n = dates(), *a = cJSON_CreateArray(); cJSON_AddItemToArray(a, cJSON_CreateNumber(r)); cJSON_AddItemToArray(a, cJSON_CreateNumber((double)time(NULL)));
  cJSON_DeleteItemFromObjectCaseSensitive(n, k); cJSON_AddItemToObject(n, k, a); if (!datesDirty) datesSaveAt = now_s() + 5; datesDirty = 1;
}
/* 1: known (*r, 0 = none known); 0: to ask (never asked, or a date not settled yet: asked again after a while) */
static int date_get(const char *k, double *r) {
  const cJSON *a = cJSON_GetObjectItemCaseSensitive(dates(), k); if (!cJSON_IsArray(a)) return 0;
  double w = cJSON_GetArrayItem(a, 0) ? cJSON_GetArrayItem(a, 0)->valuedouble : 0, at = cJSON_GetArrayItem(a, 1) ? cJSON_GetArrayItem(a, 1)->valuedouble : 0, now = (double)time(NULL);
  *r = w; if (w > 0 && w < now - 120 * 86400.0) return 1; /* long out: it stays */
  return now - at < (w > 0 ? 3 : 7) * 86400.0; /* coming or just out: again in 3 days; none given: in a week */
}
static void dates_pump(void) {
  if (!datesDirty || now_s() < datesSaveAt) return; datesDirty = 0;
  char *s = cJSON_PrintUnformatted(dates()); if (s) { cache_write("calDates", (const unsigned char *)s, strlen(s)); free(s); }
}

/* ---- episodes: the addons' calendar catalogs ---- */
static struct { int busy, pending, gotAny; double at, retryAt; Arr tmp; } S;
static int ser_eligible(const cJSON *it) {
  if (strcmp(js_str(it, "type", ""), "series") || js_bool(it, "temp", 0) || !*js_str(it, "_id", "")) return 0;
  if (*js_str(js_obj(it, "behaviorHints"), "defaultVideoId", "")) return 0; /* a single-video title */
  if (!js_bool(it, "removed", 0)) return 1;
  const cJSON *st = js_obj(it, "state"); /* out of the Library: only one watched before (its new seasons) */
  return js_num(st, "timesWatched", 0) > 0 || js_num(st, "flaggedWatched", 0) > 0 || *js_str(st, "watched", "");
}
static void ep_label(CalEnt *c, const cJSON *v) {
  char se[32]; snprintf(se, sizeof se, "S%d E%d", c->s, c->e); const char *t = js_str(v, "title", js_str(v, "name", ""));
  int generic = !*t || !strncmp(t, "Episode ", 8) || !strncmp(t, "Episodio ", 9) || !strcmp(t, "TBA");
  if (generic) snprintf(c->sub, sizeof c->sub, "%s", se); else snprintf(c->sub, sizeof c->sub, "%s \xc2\xb7 %s", se, t);
}
static void ser_take(const cJSON *metas) {
  const cJSON *m;
  cJSON_ArrayForEach(m, metas) {
    const char *id = js_str(m, "id", js_str(m, "imdb_id", "")); if (!*id) continue;
    const cJSON *l = lib_get(id); const char *nm = js_str(m, "name", l ? js_str(l, "name", "") : ""), *po = js_str(m, "poster", "");
    if (!*po && l) po = js_str(l, "poster", "");
    const cJSON *v;
    cJSON_ArrayForEach(v, js_arr(m, "videos")) {
      double r = iso_time(js_str(v, "released", js_str(v, "firstAired", ""))); if (!in_window(r)) continue;
      int s = (int)js_num(v, "season", -1), e = (int)js_num(v, "episode", js_num(v, "number", -1)); if (s <= 0 || e < 0) continue; /* (specials: not on the calendar) */
      CalEnt *c = arr_add(&S.tmp); if (!c) return;
      snprintf(c->id, sizeof c->id, "%s", id); snprintf(c->type, sizeof c->type, "series"); snprintf(c->name, sizeof c->name, "%s", nm); snprintf(c->poster, sizeof c->poster, "%s", po);
      const char *vid = js_str(v, "id", ""); if (*vid) snprintf(c->videoId, sizeof c->videoId, "%s", vid); else snprintf(c->videoId, sizeof c->videoId, "%s:%d:%d", id, s, e);
      c->kind = CAL_EP; c->s = s; c->e = e; c->ymd = ymd_of(r); ep_label(c, v);
    }
  }
}
static void ser_finish(void) {
  S.busy = 0;
  if (!S.gotAny) { free(S.tmp.v); memset(&S.tmp, 0, sizeof S.tmp); S.retryAt = now_s() + 1800; fprintf(stderr, "[calendar] no answer: asked again in 30 min\n"); return; }
  free(SE.v); SE = S.tmp; memset(&S.tmp, 0, sizeof S.tmp); S.at = now_s(); seChanged = 1;
  fprintf(stderr, "[calendar] %d episodes in the window\n", SE.n);
}
static void on_ser(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n; (void)ud; cJSON *j = st == 200 ? net_json(b) : NULL; const cJSON *ms = js_arr(j, "metasDetailed"); if (!ms) ms = js_arr(j, "metas");
  if (ms) { S.gotAny = 1; ser_take(ms); } else fprintf(stderr, "[calendar] a calendar catalog didn't answer (%d)\n", st);
  net_json_free(j); if (--S.pending <= 0) ser_finish();
}
static int cmp_pick(const void *a, const void *b) {
  const cJSON *x = *(const cJSON *const *)a, *y = *(const cJSON *const *)b; int rx = js_bool(x, "removed", 0), ry = js_bool(y, "removed", 0);
  if (rx != ry) return rx - ry; /* the Library's own first */
  double tx = iso_time(js_str(x, "_mtime", "")), ty = iso_time(js_str(y, "_mtime", "")); return tx < ty ? 1 : tx > ty ? -1 : 0;
}
static void ser_ask(void) {
  cJSON *lib = store_node("lib"); if (!cJSON_IsObject(lib)) return;
  static const cJSON *picks[2048]; int n = 0; const cJSON *it;
  cJSON_ArrayForEach(it, lib) if (n < 2048 && ser_eligible(it)) picks[n++] = it;
  qsort(picks, (size_t)n, sizeof picks[0], cmp_pick); if (n > MAXSER) n = MAXSER;
  free(S.tmp.v); memset(&S.tmp, 0, sizeof S.tmp); S.pending = 1; S.gotAny = 0; S.busy = 1;
  cJSON *a = sb_addons(); const cJSON *ad;
  if (a && n) cJSON_ArrayForEach(ad, a) { if (!sb_addon_on(ad)) continue; char base[SB_ADDON_BASE], aq[SB_ADDON_Q]; addon_base(ad, base, sizeof base); addon_query(ad, aq, sizeof aq);
    const cJSON *cat; cJSON_ArrayForEach(cat, js_arr(js_obj(ad, "manifest"), "catalogs")) {
      if (strcmp(js_str(cat, "type", ""), "series")) continue;
      const cJSON *ex; int has = 0; cJSON_ArrayForEach(ex, js_arr(cat, "extra")) if (!strcmp(js_str(ex, "name", ""), "calendarVideosIds")) has = 1;
      if (!has) continue;
      for (int i0 = 0; i0 < n; i0 += BATCH) {
        char ids[BATCH * 72] = ""; size_t o = 0; int k = 0;
        for (int i = i0; i < n && i < i0 + BATCH; i++) { const char *id = js_str(picks[i], "_id", ""); if (!addon_serves(ad, "catalog", "series", id) || o + strlen(id) + 2 >= sizeof ids) continue; o += (size_t)snprintf(ids + o, sizeof ids - o, "%s%s", k ? "," : "", id); k++; }
        if (!k) continue;
        char ex2[sizeof ids * 3 + 64] = ""; addon_extra_add(ex2, sizeof ex2, "calendarVideosIds", ids);
        char url[sizeof ex2 + SB_ADDON_REQ]; addon_url(url, sizeof url, base, "catalog", "series", js_str(cat, "id", ""), ex2); addon_q_add(url, sizeof url, aq);
        S.pending++; net_get(url, on_ser, NULL);
        fprintf(stderr, "[calendar] asking %s about %d series\n", addon_name(ad), k); } } }
  if (--S.pending <= 0) ser_finish();
}

/* ---- films: the Library's not watched yet, by Cinemeta's release date ---- */
static int fInflight, fChanged;
static void on_film(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n; char *id = ud; fInflight--; cJSON *j = st == 200 ? net_json(b) : NULL; const cJSON *m = js_obj(j, "meta");
  if (st == 200 || st == 404) { double r = iso_time(js_str(m, "released", "")); date_put(id, r); fChanged = 1; } /* (no answer at all: asked on a later look) */
  net_json_free(j); free(id);
}
static void films_build(void) {
  FE.n = 0; cJSON *lib = store_node("lib"); if (!cJSON_IsObject(lib)) return; const cJSON *it;
  cJSON_ArrayForEach(it, lib) {
    if (strcmp(js_str(it, "type", ""), "movie") || js_bool(it, "removed", 0) || js_bool(it, "temp", 0)) continue;
    const char *id = js_str(it, "_id", ""); if (strncmp(id, "tt", 2) || lib_movie_watched(it)) continue;
    double r = 0; if (!date_get(id, &r)) { if (fInflight < INFLIGHT) { char u[256]; snprintf(u, sizeof u, CINEMETA "/meta/movie/%s.json", id); fInflight++; net_get(u, on_film, strdup(id)); } if (r <= 0) continue; } /* (an old date shows while it is asked again) */
    if (!in_window(r)) continue;
    CalEnt *c = arr_add(&FE); if (!c) return;
    snprintf(c->id, sizeof c->id, "%s", id); snprintf(c->type, sizeof c->type, "movie"); snprintf(c->name, sizeof c->name, "%s", js_str(it, "name", "")); snprintf(c->poster, sizeof c->poster, "%s", js_str(it, "poster", ""));
    c->kind = CAL_FILM; c->ymd = ymd_of(r); snprintf(c->sub, sizeof c->sub, "%s", T("Movie"));
  }
}

/* ---- the next film of a collection watched: TMDB's release date ---- */
static int gInflight;
static void on_tmdb(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n; int t = (int)(intptr_t)ud; gInflight--; cJSON *j = st == 200 ? net_json(b) : NULL; char k[24]; snprintf(k, sizeof k, "tmdb:%d", t);
  if (st == 200 || st == 404) { date_put(k, iso_time(js_str(j, "release_date", ""))); fChanged = 1; }
  net_json_free(j);
}
static int cmp_mtime(const void *a, const void *b) { double x = iso_time(js_str(*(const cJSON *const *)a, "_mtime", "")), y = iso_time(js_str(*(const cJSON *const *)b, "_mtime", "")); return x < y ? 1 : x > y ? -1 : 0; }
static int part_watched(const CollPart *p) { if (!p->id[0]) return 0; const cJSON *l = lib_get(p->id); return l && lib_movie_watched(l); }
static void sagas_build(void) {
  GE.n = 0; cJSON *lib = store_node("lib"); if (!cJSON_IsObject(lib)) return;
  static const cJSON *w[1024]; int n = 0; const cJSON *it;
  cJSON_ArrayForEach(it, lib) if (n < 1024 && !strcmp(js_str(it, "type", ""), "movie") && !strncmp(js_str(it, "_id", ""), "tt", 2) && lib_movie_watched(it)) w[n++] = it;
  qsort(w, (size_t)n, sizeof w[0], cmp_mtime); if (n > MAXSAGA) n = MAXSAGA;
  static char seen[MAXSAGA][24]; int ns = 0; time_t now = time(NULL); struct tm lt; localtime_r(&now, &lt); int year = lt.tm_year + 1900;
  for (int i = 0; i < n; i++) {
    char key[24]; const char *cn = NULL; if (coll_of("movie", js_str(w[i], "_id", ""), key, sizeof key, &cn) != 1) continue;
    int dup = 0; for (int q = 0; q < ns && !dup; q++) dup = !strcmp(seen[q], key); if (dup) continue; snprintf(seen[ns++], sizeof seen[0], "%s", key);
    const Coll *c = coll_get(key); if (!c) continue;
    int lw = -1; for (int k = 0; k < c->n; k++) if (part_watched(&c->part[k])) lw = k;
    const CollPart *p = NULL; for (int k = lw + 1; k < c->n; k++) if (strcmp(c->part[k].type, "series") && !part_watched(&c->part[k])) { p = &c->part[k]; break; }
    if (!p || p->tmdb <= 0 || (p->year && p->year < year - 1)) continue; /* (an older one only not seen yet: not news) */
    if (p->id[0]) { const cJSON *l = lib_get(p->id); if (l && !js_bool(l, "removed", 0) && !js_bool(l, "temp", 0)) continue; } /* (saved already: it shows as a Library film) */
    char dk[24]; snprintf(dk, sizeof dk, "tmdb:%d", p->tmdb); double r = 0;
    if (!date_get(dk, &r)) { if (gInflight < INFLIGHT && tmdb_has_key()) { char path[48]; snprintf(path, sizeof path, "/movie/%d", p->tmdb); if (tmdb_request(path, on_tmdb, (void *)(intptr_t)p->tmdb)) gInflight++; } if (r <= 0) continue; }
    if (!in_window(r)) continue;
    CalEnt *e = arr_add(&GE); if (!e) return;
    if (p->id[0]) snprintf(e->id, sizeof e->id, "%s", p->id); else snprintf(e->id, sizeof e->id, "tmdb:%d", p->tmdb);
    snprintf(e->type, sizeof e->type, "movie"); snprintf(e->name, sizeof e->name, "%s", p->name); snprintf(e->poster, sizeof e->poster, "%s", p->poster);
    e->kind = CAL_NEXT; e->ymd = ymd_of(r); snprintf(e->sub, sizeof e->sub, "%s", c->name[0] ? T1("Next in {name}", "name", c->name) : T("Next in the collection"));
  }
}

/* ---- all of it, by day ---- */
static int cmp_key(const void *a, const void *b) { const CalEnt *x = a, *y = b; if (x->ymd != y->ymd) return x->ymd < y->ymd ? -1 : 1; int c = strcmp(x->id, y->id); if (c) return c; if (x->kind != y->kind) return x->kind - y->kind; if (x->s != y->s) return x->s - y->s; return x->e - y->e; }
static int cmp_show(const void *a, const void *b) { const CalEnt *x = a, *y = b; if (x->ymd != y->ymd) return x->ymd < y->ymd ? -1 : 1; if (x->kind != y->kind) return x->kind - y->kind; int c = strcasecmp(x->name, y->name); if (c) return c; if (x->s != y->s) return x->s - y->s; return x->e - y->e; }
static void merge(void) {
  ALL.n = 0; Arr *src[3] = { &SE, &FE, &GE };
  for (int s = 0; s < 3; s++) for (int i = 0; i < src[s]->n; i++) { CalEnt *c = arr_add(&ALL); if (!c) break; *c = src[s]->v[i]; }
  if (!ALL.n) { if (allHash) { allHash = 0; ver++; } return; }
  qsort(ALL.v, (size_t)ALL.n, sizeof *ALL.v, cmp_key);
  int o = 1; for (int i = 1; i < ALL.n; i++) { const CalEnt *p = &ALL.v[o - 1], *c = &ALL.v[i]; if (c->ymd == p->ymd && !strcmp(c->id, p->id) && c->s == p->s && c->e == p->e && (c->kind == p->kind || c->kind != CAL_EP)) continue; ALL.v[o++] = *c; } ALL.n = o; /* (two addons, or a film both saved and next) */
  qsort(ALL.v, (size_t)ALL.n, sizeof *ALL.v, cmp_show);
  unsigned h = 2166136261u; for (int i = 0; i < ALL.n; i++) { const CalEnt *c = &ALL.v[i]; h = (h ^ (unsigned)c->ymd) * 16777619u; for (const char *p = c->videoId[0] ? c->videoId : c->id; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u; h = (h ^ (unsigned)c->kind) * 16777619u; }
  if (h != allHash) { allHash = h; ver++; }
}

static unsigned seenLib; static double nextBuild; static int started;
void cal_start(void) {
  started = 1; nextBuild = 0;
  if (!S.busy && sb_signed_in() && now_s() >= S.retryAt && (!S.at || now_s() - S.at > EVERY || (seenLib != lib_version() && now_s() - S.at > 60))) { seenLib = lib_version(); ser_ask(); }
}
void cal_tick(void) {
  if (!started) return; dates_pump();
  if (now_s() < nextBuild && !fChanged) return; nextBuild = now_s() + 1; fChanged = 0;
  films_build(); sagas_build();
  unsigned h = 2166136261u; Arr *src[2] = { &FE, &GE }; /* (merged again only when something moved: a few thousand entries) */
  for (int s = 0; s < 2; s++) for (int i = 0; i < src[s]->n; i++) { const CalEnt *c = &src[s]->v[i]; h = (h ^ (unsigned)c->ymd) * 16777619u; for (const char *p = c->id; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u; }
  if (h != srcHash || seChanged) { srcHash = h; seChanged = 0; merge(); }
}
int cal_entries(const CalEnt **out) { *out = ALL.v; return ALL.n; }
int cal_busy(void) { return S.busy; }
unsigned cal_version(void) { return ver; }
