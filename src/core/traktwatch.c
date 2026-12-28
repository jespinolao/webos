/* What the connected Trakt account has watched (see traktwatch.h) */
#define _DEFAULT_SOURCE /* (timegm) */
#include "core/traktwatch.h"
#include "core/scrobble.h"
#include "core/store.h"
#include "core/profiles.h"
#include "core/net.h"
#include "core/json.h"
#include "core/mdblist.h" /* (this fork: MDBList's marks and paused positions shown with Trakt's) */
extern void plat_thread_background(int nice); /* (platform/plat.h: kept out, the test builds this alone) */
#include "cJSON.h"
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

extern int player_open(void);
extern double app_now(void);

#define CHECK_EVERY 900.0   /* Trakt's last activities: every 15 minutes */
#define AFTER_FILM  5.0     /* and a few seconds after a film is closed (what was just watched) */
#define MAX_BODY    (12L << 20) /* an answer bigger than this is left (a TV's memory first) */
#define PAGE        250         /* titles a page asked for (Trakt's most; it sends fewer with the episodes in) */
#define MAX_PAGES   200         /* and pages a list, whatever a server says */

typedef struct { char id[16]; long long at; int min; } TwM;                          /* a film: when last watched, and its minutes, every play */
typedef struct { char id[16]; long long at; int n, min; unsigned *se; long long *eat; } TwS; /* a show: its episodes (season << 16 | number, sorted) and when, and its minutes */
typedef struct { TwM *m; int nm; TwS *s; int ns; char am[40], ae[40]; int films, eps; long minF, minE; } TwData; /* am / ae: Trakt's last activity for films / episodes; watched in all: films, episodes (-1 not known) and their minutes */
static char wlActs[96]; /* the watchlist's last change as last read ("" not yet: the first read only notes it) */
static TwData *D;             /* what shows (main thread only; never changed once made, replaced whole) */
static unsigned ver = 1, gen = 1;  /* gen: the connection's; an answer for an earlier one is dropped */
static struct { int loaded, busy, needM, needE, needP, wasOpen, writes, want; char pa[80]; double nextAt; char am[40], ae[40]; TwM *m; int nm; TwS *s; int ns; int haveM, haveE, page; unsigned sum; } W; /* want: the totals asked for; page, sum: the page of a list being read, and the one before it */

static void data_free(TwData *d) { if (!d) return; free(d->m); for (int i = 0; i < d->ns; i++) { free(d->s[i].se); free(d->s[i].eat); } free(d->s); free(d); }
static long long iso_t(const char *s) { struct tm t; memset(&t, 0, sizeof t);
  if (!s || sscanf(s, "%d-%d-%dT%d:%d:%d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec) != 6) return 0;
  t.tm_year -= 1900; t.tm_mon -= 1; return (long long)timegm(&t); }
static int cmp_m(const void *a, const void *b) { return strcmp(((const TwM *)a)->id, ((const TwM *)b)->id); }
static int cmp_s(const void *a, const void *b) { return strcmp(((const TwS *)a)->id, ((const TwS *)b)->id); }
static int is_tt(const char *id) { return id && id[0] == 't' && id[1] == 't' && strlen(id) < 16; }

/* ---- reading: Trakt's answers and the disk copy, on a thread of their own ---- */
/* the id a title is kept under: IMDb's; without one Trakt's own (it counts as watched, no mark is looked for by it) */
static void title_id(const cJSON *t, char *out, size_t cap) { const cJSON *ids = js_obj(t, "ids"); const char *im = js_str(ids, "imdb", "");
  if (is_tt(im)) snprintf(out, cap, "%s", im); else snprintf(out, cap, "trakt:%u", (unsigned)js_num(ids, "trakt", 0) % 1000000000u); }
/* a page of /sync/watched/movies?extended=full, added to those before it: [{ plays, last_watched_at, movie: { runtime, ids: { imdb, trakt } } }].
   0: no memory for it */
static int add_movies(const cJSON *j, TwM **list, int *n) {
  TwM *m = realloc(*list, (size_t)(*n + cJSON_GetArraySize(j) + 1) * sizeof *m); if (!m) return 0; *list = m; const cJSON *e;
  cJSON_ArrayForEach(e, j) { const cJSON *t = js_obj(e, "movie"); TwM *o = &m[(*n)++]; memset(o, 0, sizeof *o); title_id(t, o->id, sizeof o->id);
    o->at = iso_t(js_str(e, "last_watched_at", "")); o->min = (int)(js_num(e, "plays", 1) * js_num(t, "runtime", 0)); }
  qsort(m, (size_t)*n, sizeof *m, cmp_m); int k = 0; /* (one on two pages, the list having moved meanwhile: once, the newer) */
  for (int i = 0; i < *n; i++) { if (!k || strcmp(m[k - 1].id, m[i].id)) m[k++] = m[i]; else if (m[i].at > m[k - 1].at) m[k - 1] = m[i]; }
  *n = k; return 1; }
static int cmp_u(const void *a, const void *b) { unsigned x = *(const unsigned *)a, y = *(const unsigned *)b; return x < y ? -1 : x > y; }
/* a page of /sync/watched/shows?extended=full,progress (its seasons come only when asked for), added to those before it:
   [{ plays, last_watched_at, show: { runtime, ids: { imdb, trakt } }, seasons: [{ number, episodes: [{ number, last_watched_at }] }] }].
   0: no memory for it */
static int add_shows(const cJSON *j, TwS **list, int *n) {
  TwS *s = realloc(*list, (size_t)(*n + cJSON_GetArraySize(j) + 1) * sizeof *s); if (!s) return 0; *list = s; const cJSON *e;
  cJSON_ArrayForEach(e, j) { const cJSON *t = js_obj(e, "show"), *se, *ep;
    int ne = 0; cJSON_ArrayForEach(se, js_arr(e, "seasons")) ne += cJSON_GetArraySize(js_arr(se, "episodes"));
    TwS *o = &s[*n]; memset(o, 0, sizeof *o); title_id(t, o->id, sizeof o->id); o->at = iso_t(js_str(e, "last_watched_at", ""));
    o->se = calloc(ne ? ne : 1, sizeof *o->se); o->eat = calloc(ne ? ne : 1, sizeof *o->eat); if (!o->se || !o->eat) { free(o->se); free(o->eat); return 0; }
    /* (sorted by season and number with their times: an insertion keeps both arrays in step) */
    cJSON_ArrayForEach(se, js_arr(e, "seasons")) { int sn = (int)js_num(se, "number", -1); if (sn < 0 || sn > 0xffff) continue;
      cJSON_ArrayForEach(ep, js_arr(se, "episodes")) { int en = (int)js_num(ep, "number", -1); if (en < 0 || en > 0xffff || o->n >= ne) continue;
        unsigned k = (unsigned)sn << 16 | (unsigned)en; long long at = iso_t(js_str(ep, "last_watched_at", "")); int i = o->n++;
        while (i > 0 && o->se[i - 1] > k) { o->se[i] = o->se[i - 1]; o->eat[i] = o->eat[i - 1]; i--; } o->se[i] = k; o->eat[i] = at; } }
    o->min = (int)(js_num(e, "plays", o->n) * js_num(t, "runtime", 0)); (*n)++; }
  qsort(s, (size_t)*n, sizeof *s, cmp_s); int k = 0; /* (once each, as the films) */
  for (int i = 0; i < *n; i++) { if (!k || strcmp(s[k - 1].id, s[i].id)) { s[k++] = s[i]; continue; }
    TwS old = s[i]; if (old.at > s[k - 1].at) { old = s[k - 1]; s[k - 1] = s[i]; } free(old.se); free(old.eat); }
  *n = k; return 1; }
/* the disk copy: {"v":2,"am","ae","t":[films, their minutes, episodes, their minutes],"m":[[id,at]...],"s":[[id,at,[s,e,at,...]]...]}.
   One from before (no "v") was read when Trakt no longer sent the shows' episodes unasked, nor more than a page of a
   list: shown until both lists are read again, whatever Trakt's last activity (none kept: never the same) */
static TwData *from_disk(const cJSON *j) {
  TwData *d = calloc(1, sizeof *d); if (!d) return NULL; const cJSON *t = js_arr(j, "t"); d->films = d->eps = -1;
  if (js_num(j, "v", 1) >= 2 && cJSON_GetArraySize(t) == 4) { snprintf(d->am, sizeof d->am, "%s", js_str(j, "am", "")); snprintf(d->ae, sizeof d->ae, "%s", js_str(j, "ae", ""));
    double x[4]; for (int i = 0; i < 4; i++) { const cJSON *y = cJSON_GetArrayItem(t, i); x[i] = cJSON_IsNumber(y) ? y->valuedouble : 0; } d->films = (int)x[0]; d->minF = (long)x[1]; d->eps = (int)x[2]; d->minE = (long)x[3]; }
  const cJSON *ma = js_arr(j, "m"), *sa = js_arr(j, "s"), *e; int cm = cJSON_GetArraySize(ma), cs = cJSON_GetArraySize(sa);
  d->m = calloc(cm ? cm : 1, sizeof *d->m); d->s = calloc(cs ? cs : 1, sizeof *d->s); if (!d->m || !d->s) { data_free(d); return NULL; }
  cJSON_ArrayForEach(e, ma) { const cJSON *id = cJSON_GetArrayItem(e, 0); if (!cJSON_IsString(id) || !is_tt(id->valuestring)) continue;
    const cJSON *at = cJSON_GetArrayItem(e, 1); snprintf(d->m[d->nm].id, sizeof d->m[d->nm].id, "%s", id->valuestring); d->m[d->nm].at = cJSON_IsNumber(at) ? (long long)at->valuedouble : 0; d->nm++; }
  cJSON_ArrayForEach(e, sa) { const cJSON *id = cJSON_GetArrayItem(e, 0), *eps = cJSON_GetArrayItem(e, 2); if (!cJSON_IsString(id) || !is_tt(id->valuestring) || !cJSON_IsArray(eps)) continue;
    TwS *o = &d->s[d->ns]; int ne = cJSON_GetArraySize(eps) / 3; snprintf(o->id, sizeof o->id, "%s", id->valuestring); const cJSON *at = cJSON_GetArrayItem(e, 1); o->at = cJSON_IsNumber(at) ? (long long)at->valuedouble : 0;
    o->se = calloc(ne ? ne : 1, sizeof *o->se); o->eat = calloc(ne ? ne : 1, sizeof *o->eat); if (!o->se || !o->eat) { free(o->se); free(o->eat); continue; }
    const cJSON *x = eps->child; for (int i = 0; i < ne && x && x->next && x->next->next; i++) { o->se[i] = (unsigned)x->valuedouble << 16 | (unsigned)x->next->valuedouble; o->eat[i] = (long long)x->next->next->valuedouble; x = x->next->next->next; o->n++; }
    d->ns++; }
  qsort(d->m, d->nm, sizeof *d->m, cmp_m); qsort(d->s, d->ns, sizeof *d->s, cmp_s); /* (kept sorted, sorted again in case) */
  return d; }
static char *to_disk(const TwData *d) {
  cJSON *o = cJSON_CreateObject(), *ma = NULL, *sa = NULL; cJSON_AddNumberToObject(o, "v", 2); cJSON_AddStringToObject(o, "am", d->am); cJSON_AddStringToObject(o, "ae", d->ae);
  { double x[4] = { d->films, (double)d->minF, d->eps, (double)d->minE }; cJSON_AddItemToObject(o, "t", cJSON_CreateDoubleArray(x, 4)); }
  ma = cJSON_AddArrayToObject(o, "m"); sa = cJSON_AddArrayToObject(o, "s");
  for (int i = 0; i < d->nm; i++) { cJSON *e = cJSON_CreateArray(); cJSON_AddItemToArray(e, cJSON_CreateString(d->m[i].id)); cJSON_AddItemToArray(e, cJSON_CreateNumber((double)d->m[i].at)); cJSON_AddItemToArray(ma, e); }
  for (int i = 0; i < d->ns; i++) { const TwS *s = &d->s[i]; cJSON *e = cJSON_CreateArray(), *eps = cJSON_CreateArray(); cJSON_AddItemToArray(e, cJSON_CreateString(s->id)); cJSON_AddItemToArray(e, cJSON_CreateNumber((double)s->at));
    for (int k = 0; k < s->n; k++) { cJSON_AddItemToArray(eps, cJSON_CreateNumber(s->se[k] >> 16)); cJSON_AddItemToArray(eps, cJSON_CreateNumber(s->se[k] & 0xffff)); cJSON_AddItemToArray(eps, cJSON_CreateNumber((double)s->eat[k])); }
    cJSON_AddItemToArray(e, eps); cJSON_AddItemToArray(sa, e); }
  char *t = cJSON_PrintUnformatted(o); cJSON_Delete(o); return t; }
static void disk_path(char *p, size_t cap) { char nm[200]; profiles_person_file("trakt-watched.json", nm, sizeof nm); snprintf(p, cap, "%s/%s", store_data_dir(), nm); } /* (the person in use: main keeps today's name) */

typedef struct { int kind, gen; char *body; char path[1200]; TwData *d; TwM *m; int nm; TwS *s; int ns, got; unsigned sum; } Job; /* kind: 0 the disk copy, 1 a page of films, 2 of shows (m, s: with those before it; got: how many it had, -1 not read; sum: what it was), 3 a write */
static void job_done(int st, const unsigned char *b, size_t n, void *ud);
static void *job_run(void *a) { Job *k = a; plat_thread_background(5);
  if (k->kind == 3) { char tmp[1300]; snprintf(tmp, sizeof tmp, "%s.tmp", k->path); FILE *f = fopen(tmp, "wb"); size_t len = strlen(k->body);
    if (f) { size_t w = fwrite(k->body, 1, len, f); fclose(f); if (w == len) rename(tmp, k->path); else remove(tmp); } free(k->body); k->body = NULL; net_file("", job_done, k); return NULL; } /* (whole or not at all; then told: written for a connection gone meanwhile, it goes) */
  if (k->kind == 0) { FILE *f = fopen(k->path, "rb"); if (f) { fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
      if (n > 0 && n < MAX_BODY) { char *t = malloc((size_t)n + 1); if (t && fread(t, 1, (size_t)n, f) == (size_t)n) { t[n] = 0; cJSON *j = cJSON_Parse(t); if (j) k->d = from_disk(j); cJSON_Delete(j); } free(t); } fclose(f); } }
  else { k->sum = 2166136261u; for (const char *c = k->body; *c; c++) k->sum = (k->sum ^ (unsigned char)*c) * 16777619u;
    cJSON *j = cJSON_Parse(k->body); free(k->body); k->body = NULL; k->got = cJSON_IsArray(j) ? cJSON_GetArraySize(j) : -1;
    if (k->got > 0 && !(k->kind == 1 ? add_movies(j, &k->m, &k->nm) : add_shows(j, &k->s, &k->ns))) k->got = -1; cJSON_Delete(j); }
  net_file("", job_done, k); return NULL; } /* (handed back on the drawing thread's next frame) */
static void job_start(Job *k) { pthread_t t; if (pthread_create(&t, NULL, job_run, k) == 0) { pthread_detach(t); return; } job_run(k); }

/* ---- the checks ---- */
static void finish(int ok) { /* the new picture: what was asked again, what was not kept */
  if (ok && (W.haveM || W.haveE)) { TwData *d = calloc(1, sizeof *d);
    if (d) { snprintf(d->am, sizeof d->am, "%s", W.haveM ? W.am : D ? D->am : ""); snprintf(d->ae, sizeof d->ae, "%s", W.haveE ? W.ae : D ? D->ae : ""); /* (a part not read again keeps its own: never marked as read) */
      d->films = D ? D->films : -1; d->eps = D ? D->eps : -1; d->minF = D ? D->minF : 0; d->minE = D ? D->minE : 0;
      if (W.haveM) { d->m = W.m; d->nm = W.nm; W.m = NULL; d->films = d->nm; d->minF = 0; for (int i = 0; i < d->nm; i++) d->minF += d->m[i].min; } else if (D) { d->m = D->m; d->nm = D->nm; D->m = NULL; D->nm = 0; }
      if (W.haveE) { d->s = W.s; d->ns = W.ns; W.s = NULL; d->eps = 0; d->minE = 0; for (int i = 0; i < d->ns; i++) { d->eps += d->s[i].n; d->minE += d->s[i].min; } } else if (D) { d->s = D->s; d->ns = D->ns; D->s = NULL; D->ns = 0; }
      if (!d->m) d->m = calloc(1, sizeof *d->m); if (!d->s) d->s = calloc(1, sizeof *d->s);
      data_free(D); D = d; ver++; fprintf(stderr, "[trakt] watched: %d films, %d shows, %d episodes%s%s\n", d->nm, d->ns, d->eps, W.haveM ? " (films asked again)" : "", W.haveE ? " (episodes asked again)" : "");
      Job *k = calloc(1, sizeof *k); if (k) { k->kind = 3; k->gen = (int)gen; disk_path(k->path, sizeof k->path); k->body = to_disk(D); if (k->body) { W.writes++; job_start(k); } else free(k); } } }
  free(W.m); W.m = NULL; if (W.s) { for (int i = 0; i < W.ns; i++) { free(W.s[i].se); free(W.s[i].eat); } free(W.s); W.s = NULL; }
  W.nm = W.ns = W.haveM = W.haveE = 0; W.busy = 0; }
static void on_list(int st, const unsigned char *b, size_t n, void *ud);
/* a list, page by page up to an empty one (Trakt may send fewer titles than asked, never told by how many came); a show's
   episodes and the lengths come only when asked for (extended) */
static int ask_page(int shows) { char p[100]; snprintf(p, sizeof p, "/sync/watched/%s&page=%d&limit=%d", shows ? "shows?extended=full,progress" : "movies?extended=full", W.page, PAGE);
  return scrobble_get(p, on_list, (void *)(uintptr_t)(gen << 1 | (unsigned)shows)); }
/* ---- paused positions: a short list, read here (never kept on disk: asked at the start and when Trakt's pauses move) ---- */
static TwPlay *PB; static int npb; static char pbActs[80];
static int dropped(long long pid) { const cJSON *d = store_node("twPbDrop"), *e; if (cJSON_IsArray(d)) cJSON_ArrayForEach(e, d) if (cJSON_IsNumber(e) && (long long)e->valuedouble == pid) return 1; return 0; }
static int cmp_play(const void *a, const void *b) { long long x = ((const TwPlay *)a)->at, y = ((const TwPlay *)b)->at; return x < y ? 1 : x > y ? -1 : 0; }
static void ask_next(void);
/* /sync/playback: [{ id, progress (%), paused_at, type: movie|episode, movie: { title, ids }, episode: { season, number }, show: { title, ids } }] */
static void on_playback(int st, const unsigned char *b, size_t n, void *ud) {
  if ((unsigned)(uintptr_t)ud != gen) return; cJSON *j = st == 200 && (long)n < MAX_BODY ? net_json(b) : NULL;
  if (cJSON_IsArray(j)) { int cap = cJSON_GetArraySize(j), k = 0; TwPlay *p = calloc(cap ? cap : 1, sizeof *p); const cJSON *e;
    if (p) { cJSON_ArrayForEach(e, j) { long long pid = (long long)js_num(e, "id", 0); double pr = js_num(e, "progress", 0); if (pr <= 0 || pr >= 100 || dropped(pid)) continue;
        int ep = !strcmp(js_str(e, "type", ""), "episode"); const cJSON *m = js_obj(e, ep ? "show" : "movie"); const char *id = js_str(js_obj(m, "ids"), "imdb", ""); if (!is_tt(id)) continue;
        TwPlay *o = &p[k]; o->pid = pid; snprintf(o->id, sizeof o->id, "%s", id); snprintf(o->title, sizeof o->title, "%s", js_str(m, "title", "")); o->pct = (float)(pr / 100); o->at = iso_t(js_str(e, "paused_at", ""));
        if (ep) { const cJSON *x = js_obj(e, "episode"); int sn = (int)js_num(x, "season", -1), en = (int)js_num(x, "number", -1); if (sn < 0 || en < 0) continue; snprintf(o->vid, sizeof o->vid, "%s:%d:%d", id, sn, en); snprintf(o->type, sizeof o->type, "series"); }
        else { snprintf(o->vid, sizeof o->vid, "%s", id); snprintf(o->type, sizeof o->type, "movie"); }
        k++; }
      qsort(p, k, sizeof *p, cmp_play); free(PB); PB = p; npb = k; snprintf(pbActs, sizeof pbActs, "%s", W.pa); ver++; fprintf(stderr, "[trakt] %d paused position(s)\n", k); } }
  else if (st) fprintf(stderr, "[trakt] paused positions not read (%d)\n", st);
  net_json_free(j); ask_next(); }
static void ask_next(void) {
  if (W.needM && !W.haveM) { W.needM = 0; W.page = 1; W.sum = 0; if (ask_page(0)) return; finish(0); return; }
  if (W.needE && !W.haveE) { W.needE = 0; W.page = 1; W.sum = 0; if (ask_page(1)) return; finish(0); return; }
  if (W.needP) { W.needP = 0; if (scrobble_get("/sync/playback", on_playback, (void *)(uintptr_t)gen)) return; }
  finish(1); }
static void on_list(int st, const unsigned char *b, size_t n, void *ud) {
  unsigned g = (unsigned)(uintptr_t)ud >> 1; int shows = (int)((uintptr_t)ud & 1); if (g != gen) return; /* (another connection meanwhile) */
  if (st != 200 || !b || (long)n > MAX_BODY) { fprintf(stderr, "[trakt] watched %s not read (%d, %ld bytes)\n", shows ? "shows" : "films", st, (long)n); finish(W.haveM || W.haveE); return; }
  Job *k = calloc(1, sizeof *k); if (!k || !(k->body = malloc(n + 1))) { free(k); finish(0); return; } memcpy(k->body, b, n); k->body[n] = 0; k->kind = shows ? 2 : 1; k->gen = (int)g;
  if (shows) { k->s = W.s; k->ns = W.ns; W.s = NULL; W.ns = 0; } else { k->m = W.m; k->nm = W.nm; W.m = NULL; W.nm = 0; } /* (the pages before it) */
  job_start(k); }
static void job_done(int st, const unsigned char *b, size_t n, void *ud) { (void)st; (void)b; (void)n; Job *k = ud;
  if (k->kind == 3) { W.writes--; if ((unsigned)k->gen != gen) remove(k->path); free(k); return; } /* (another account's must never be read back) */
  if ((unsigned)k->gen != gen) { if (k->d) data_free(k->d); free(k->m); if (k->s) { for (int i = 0; i < k->ns; i++) { free(k->s[i].se); free(k->s[i].eat); } free(k->s); } free(k); return; }
  if (k->kind == 0) { if (k->d && !D) { D = k->d; ver++; fprintf(stderr, "[trakt] watched, kept: %d films, %d shows\n", D->nm, D->ns); } else data_free(k->d); free(k); return; }
  int shows = k->kind == 2, got = k->got, again = k->sum == W.sum; W.sum = k->sum; /* (again: a server that knows no pages, the same one for ever) */
  if (shows) { W.s = k->s; W.ns = k->ns; } else { W.m = k->m; W.nm = k->nm; } free(k);
  if (got > 0 && !again && W.page < MAX_PAGES) { W.page++; if (!ask_page(shows)) finish(W.haveM || W.haveE); return; }
  if (got >= 0) { if (shows) W.haveE = 1; else W.haveM = 1; } /* (whole; one with a page not read: what was here stays) */
  ask_next(); }
void (*tw_watchlist_hook)(void); int (*tw_rows_hook)(void);
static int trakt_marks(void), trakt_cw(void);
static void on_acts(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n; if ((unsigned)(uintptr_t)ud != gen) return; cJSON *j = st == 200 ? net_json(b) : NULL;
  if (!j) { net_json_free(j); W.busy = 0; if (st) fprintf(stderr, "[trakt] last activities not read (%d)\n", st); return; }
  { char wl[96]; snprintf(wl, sizeof wl, "%s|%s", js_str(js_obj(j, "movies"), "watchlisted_at", ""), js_str(js_obj(j, "shows"), "watchlisted_at", "")); /* (a title added to the watchlist or taken off it elsewhere: Home's Trakt Watchlist rows asked again) */
    if (wlActs[0] && strcmp(wl, wlActs) && tw_watchlist_hook) { fprintf(stderr, "[trakt] the watchlist changed: its rows again\n"); tw_watchlist_hook(); } snprintf(wlActs, sizeof wlActs, "%s", wl); }
  snprintf(W.am, sizeof W.am, "%s", js_str(js_obj(j, "movies"), "watched_at", "")); snprintf(W.ae, sizeof W.ae, "%s", js_str(js_obj(j, "episodes"), "watched_at", ""));
  snprintf(W.pa, sizeof W.pa, "%s|%s", js_str(js_obj(j, "movies"), "paused_at", ""), js_str(js_obj(j, "episodes"), "paused_at", "")); net_json_free(j);
  int marks = trakt_marks() || W.want; W.needM = marks && (!D || strcmp(W.am, D->am)); W.needE = marks && (!D || strcmp(W.ae, D->ae)); W.needP = trakt_cw() && strcmp(W.pa, pbActs); W.haveM = W.haveE = 0;
  if (!W.needM && !W.needE && !W.needP) { W.busy = 0; return; } /* (nothing new: nothing asked) */
  ask_next(); }

void tw_check_soon(void) { double now = app_now(); if (W.nextAt > now + 1) W.nextAt = now + 1; mdbw_check_soon(); }
/* Trakt's own (its reads and calls); tw_on / tw_cw_on: Trakt's or MDBList's, what shows */
static int trakt_marks(void) { return scrobble_state() == TRAKT_LINKED && strcmp(store_get("traktMarks", "true"), "false") != 0; }
static int trakt_cw(void) { return scrobble_state() == TRAKT_LINKED && strcmp(store_get("traktCw", "true"), "false") != 0; }
int tw_on(void) { return trakt_marks() || mdbw_on(); }
int tw_cw_on(void) { return trakt_cw() || mdbw_on(); }
unsigned tw_ver(void) { return ver + mdbw_ver() * 7919u; }
void tw_tick(void) {
  if (scrobble_state() != TRAKT_LINKED) return;
  double now = app_now();
  if (!W.loaded && !W.writes) { W.loaded = 1; /* (never while a write is out: one for a connection gone could be read back) */ W.nextAt = now + 5; Job *k = calloc(1, sizeof *k); if (k) { k->kind = 0; k->gen = (int)gen; disk_path(k->path, sizeof k->path); job_start(k); } } /* the disk copy first, Trakt a moment after the start */
  int open = player_open(); if (W.wasOpen && !open) W.nextAt = now + AFTER_FILM; W.wasOpen = open; /* (closed: what was just watched, a moment later) */
  if ((!trakt_marks() && !trakt_cw() && !W.want && !(tw_rows_hook && tw_rows_hook())) || W.busy || now < W.nextAt || open) return; /* (never while a film plays) */
  W.nextAt = now + CHECK_EVERY; if (scrobble_get("/sync/last_activities", on_acts, (void *)(uintptr_t)gen)) W.busy = 1; }

/* ---- what shows ---- */
static const TwM *find_m(const char *id) { if (!D || !is_tt(id)) return NULL; TwM k; memset(&k, 0, sizeof k); snprintf(k.id, sizeof k.id, "%s", id); return bsearch(&k, D->m, D->nm, sizeof *D->m, cmp_m); }
static const TwS *find_s(const char *id) { if (!D || !is_tt(id)) return NULL; TwS k; memset(&k, 0, sizeof k); snprintf(k.id, sizeof k.id, "%s", id); return bsearch(&k, D->s, D->ns, sizeof *D->s, cmp_s); }
static long long ep_at(const TwS *s, int season, int ep) { if (!s || season < 0 || ep < 0) return -1; unsigned k = (unsigned)season << 16 | (unsigned)ep; const unsigned *p = bsearch(&k, s->se, s->n, sizeof *s->se, cmp_u); return p ? s->eat[p - s->se] : -1; }
/* hidden here by hand: the time it was hidden (0 none); a newer play on Trakt shows it again */
static long long hidden_at(const char *key) { const cJSON *t = store_node("twHide"), *h = cJSON_IsObject(t) ? cJSON_GetObjectItemCaseSensitive(t, key) : NULL; return cJSON_IsNumber(h) ? (long long)h->valuedouble : 0; }
static void hide_set(const char *key, int on) {
  cJSON *h = store_node("twHide"); cJSON *c = cJSON_IsObject(h) ? cJSON_Duplicate(h, 1) : cJSON_CreateObject(); if (!c) return;
  cJSON_DeleteItemFromObjectCaseSensitive(c, key); if (on) cJSON_AddNumberToObject(c, key, (double)time(NULL));
  if (cJSON_GetArraySize(c) > 2000) cJSON_DeleteItemFromArray(c, 0); /* (the oldest go: a hidden mark is a small thing) */
  store_set_node("twHide", c); ver++; }
int tw_movie(const char *id) { if (!tw_on()) return 0; const TwM *m = trakt_marks() ? find_m(id) : NULL; long long at = m ? m->at : 0, ma = mdbw_movie(id); if (!m && !ma) return 0; if (ma > at) at = ma; long long h = hidden_at(id); return !h || at > h; }
int tw_show_known(const char *id) { return (trakt_marks() && find_s(id) != NULL) || mdbw_show(id); }
int tw_ep(const char *showId, int season, int episode) {
  if (!tw_on()) return 0; long long at = trakt_marks() ? ep_at(find_s(showId), season, episode) : -1, ma = mdbw_ep(showId, season, episode); if (ma > at) at = ma; if (at < 0) return 0;
  char key[48]; snprintf(key, sizeof key, "%s:%d:%d", showId, season, episode); long long h = hidden_at(key); return !h || at > h; }

int tw_totals(int *films, int *eps, long *min) {
  if (scrobble_state() != TRAKT_LINKED) return 0;
  if (!trakt_marks() && !W.want) { double now = app_now(); W.want = 1; if (W.nextAt > now + 1) W.nextAt = now + 1; } /* (the lists are not read for the marks: now for this) */
  if (!D || D->films < 0 || D->eps < 0) return 0; *films = D->films; *eps = D->eps; *min = D->minF + D->minE; return 1; }

/* ---- by hand ---- */
static void on_added(int st, const unsigned char *b, size_t n, void *ud) { (void)b; (void)n; (void)ud;
  if (st == 201 || st == 200) { fprintf(stderr, "[trakt] added to the history by hand\n"); if (W.nextAt > app_now() + AFTER_FILM) W.nextAt = app_now() + AFTER_FILM; } /* (read back soon: the marks then come from Trakt too) */
  else fprintf(stderr, "[trakt] the history not added to (%d)%s\n", st, st == 420 ? ": the account's limit" : ""); }
static int may_add(void) { return trakt_marks() && scrobble_on(); } /* (tracking switched off: nothing told to Trakt) */
/* unmarked by hand: hidden here; with Unmarking removes from Trakt on (off by default), taken off Trakt's history
   too, every play of it, so other apps and services stop counting it */
static int may_remove(void) { return may_add() && !strcmp(store_get("traktUnmark", "false"), "true"); }
static void on_removed(int st, const unsigned char *b, size_t n, void *ud) { (void)b; (void)n; (void)ud;
  if (st == 200 || st == 201) { fprintf(stderr, "[trakt] removed from the history by hand\n"); if (W.nextAt > app_now() + AFTER_FILM) W.nextAt = app_now() + AFTER_FILM; } /* (read back soon: then gone from Trakt's copy too) */
  else fprintf(stderr, "[trakt] the history not removed from (%d)\n", st); }
void tw_mark_movie(const char *id, int on) {
  if (!tw_on() || !is_tt(id)) return;
  if (!on) { if (find_m(id) || mdbw_movie(id)) hide_set(id, 1); /* hidden here (Trakt's or MDBList's); removed from Trakt only when asked to */
    if (!may_remove()) return; /* (asked: sent even when Trakt's copy here hasn't it yet, as one marked a moment ago) */
    cJSON *o = cJSON_CreateObject(), *ms = cJSON_AddArrayToObject(o, "movies"), *m = cJSON_CreateObject(), *ids = cJSON_AddObjectToObject(m, "ids");
    cJSON_AddStringToObject(ids, "imdb", id); cJSON_AddItemToArray(ms, m); scrobble_post("/sync/history/remove", o, on_removed, NULL); return; }
  if (hidden_at(id)) hide_set(id, 0);
  if (!may_add() || find_m(id)) return; /* (Trakt has it: a second play would count it twice) */
  cJSON *o = cJSON_CreateObject(), *ms = cJSON_AddArrayToObject(o, "movies"), *m = cJSON_CreateObject(), *ids = cJSON_AddObjectToObject(m, "ids");
  cJSON_AddStringToObject(ids, "imdb", id); cJSON_AddItemToArray(ms, m); scrobble_post("/sync/history", o, on_added, NULL); }
/* the episodes to add (those Trakt hasn't) or to remove (every one asked: Trakt's copy here may not have one marked a
   moment ago yet, and one it hasn't is no harm), to the history in one call; none: nothing sent */
static void eps_post(const char *showId, const TwS *s, const int *se, int n, int remove) {
  cJSON *o = cJSON_CreateObject(), *shows = cJSON_AddArrayToObject(o, "shows"), *sh = cJSON_CreateObject(), *ids = cJSON_AddObjectToObject(sh, "ids"), *seasons = cJSON_AddArrayToObject(sh, "seasons"); int added = 0;
  cJSON_AddStringToObject(ids, "imdb", showId);
  for (int i = 0; i < n; i++) { int sn = se[2 * i], en = se[2 * i + 1]; if (sn < 0 || en < 0 || (!remove && ep_at(s, sn, en) >= 0)) continue; /* (to add: Trakt has it) */
    cJSON *sea = NULL, *x; cJSON_ArrayForEach(x, seasons) if ((int)js_num(x, "number", -1) == sn) { sea = x; break; }
    if (!sea) { sea = cJSON_CreateObject(); cJSON_AddNumberToObject(sea, "number", sn); cJSON_AddArrayToObject(sea, "episodes"); cJSON_AddItemToArray(seasons, sea); }
    cJSON *e = cJSON_CreateObject(); cJSON_AddNumberToObject(e, "number", en); cJSON_AddItemToArray(cJSON_GetObjectItemCaseSensitive(sea, "episodes"), e); added++; }
  cJSON_AddItemToArray(shows, sh); if (!added) { cJSON_Delete(o); return; }
  scrobble_post(remove ? "/sync/history/remove" : "/sync/history", o, remove ? on_removed : on_added, NULL); }
void tw_mark_eps(const char *showId, const int *se, int n, int on) {
  if (!tw_on() || !is_tt(showId) || n <= 0) return; const TwS *s = find_s(showId); char key[48];
  if (!on) { for (int i = 0; i < n; i++) if (ep_at(s, se[2 * i], se[2 * i + 1]) >= 0 || mdbw_ep(showId, se[2 * i], se[2 * i + 1]) >= 0) { snprintf(key, sizeof key, "%s:%d:%d", showId, se[2 * i], se[2 * i + 1]); hide_set(key, 1); }
    if (may_remove()) eps_post(showId, s, se, n, 1); return; } /* (removed from Trakt only when asked to) */
  for (int i = 0; i < n; i++) { snprintf(key, sizeof key, "%s:%d:%d", showId, se[2 * i], se[2 * i + 1]); if (hidden_at(key)) hide_set(key, 0); }
  if (may_add()) eps_post(showId, s, se, n, 0); }
/* Trakt's and MDBList's paused positions as one list, newest first, one entry an episode or film (both are told the
   same plays: the newer wins) */
static TwPlay *MG; static int nmg; static unsigned mgv;
static void merge(void) { unsigned v = ver * 31u + mdbw_ver() + (trakt_cw() ? 1u : 0u); if (v == mgv && (MG || !nmg)) return; mgv = v;
  const TwPlay *mp; int nm = mdbw_plays(&mp), nt = trakt_cw() ? npb : 0; free(MG); MG = calloc((size_t)(nt + nm) + 1, sizeof *MG); nmg = 0; if (!MG) return;
  for (int i = 0; i < nt; i++) MG[nmg++] = PB[i]; for (int i = 0; i < nm; i++) MG[nmg++] = mp[i];
  qsort(MG, (size_t)nmg, sizeof *MG, cmp_play); int k = 0;
  for (int i = 0; i < nmg; i++) { int dup = 0; for (int j = 0; j < k; j++) if (!strcmp(MG[j].vid, MG[i].vid)) { dup = 1; break; } if (!dup) MG[k++] = MG[i]; } nmg = k; }
/* a rating (this fork): the app's marks as Trakt ratings, while connected and tracking (rating 0: taken away) */
static void on_rated(int st, const unsigned char *b, size_t n, void *ud) { (void)b; (void)n; fprintf(stderr, "[trakt] rating %s (%d)\n", ud ? "set" : "removed", st); }
void tw_rate(const char *id, int series, int season, int episode, int rating) {
  if (scrobble_state() != TRAKT_LINKED || !scrobble_on() || !is_tt(id)) return; cJSON *o = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(o, series ? "shows" : "movies"), *e = cJSON_CreateObject(), *ids = cJSON_AddObjectToObject(e, "ids");
  cJSON_AddStringToObject(ids, "imdb", id); cJSON *r = e; /* (an episode: under its show, by season and number) */
  if (series && season >= 0 && episode > 0) { cJSON *ss = cJSON_AddArrayToObject(e, "seasons"), *sn = cJSON_CreateObject(); cJSON_AddNumberToObject(sn, "number", season); cJSON *es = cJSON_AddArrayToObject(sn, "episodes"); r = cJSON_CreateObject(); cJSON_AddNumberToObject(r, "number", episode); cJSON_AddItemToArray(es, r); cJSON_AddItemToArray(ss, sn); }
  if (rating > 0) cJSON_AddNumberToObject(r, "rating", rating); cJSON_AddItemToArray(a, e);
  scrobble_post(rating > 0 ? "/sync/ratings" : "/sync/ratings/remove", o, on_rated, rating > 0 ? (void *)1 : NULL); }
/* (this fork) the person's own rating, 1-10 as MDBList and Trakt keep it: one set on this TV is shown until MDBList's ratings
   are read again after it (then MDBList's); kept as "uRate": {id: [rating, when]} */
int tw_rating_on(void) { return mdbw_on() || (scrobble_state() == TRAKT_LINKED && scrobble_on()); }
/* a rating's key: a film or show "tt1", an episode "tt1:season:episode" (the show's id and its numbers) */
static int rate_key(const char *k, char *im, size_t cap, int *s, int *e) { *s = -1; *e = 0; if (!k || strncmp(k, "tt", 2) || strlen(k) >= 32) return 0; snprintf(im, cap, "%s", k); char *c = strchr(im, ':');
  if (c) { *c = 0; if (sscanf(c + 1, "%d:%d", s, e) != 2 || *s < 0 || *e < 1) return 0; } return is_tt(im); }
int tw_rating(const char *id) { char im[32]; int s_, e_; if (!rate_key(id, im, sizeof im, &s_, &e_)) return 0; long long at = 0; int r = mdbw_rating(id, &at);
  const cJSON *e = cJSON_GetObjectItemCaseSensitive(store_node("uRate"), id), *v = cJSON_GetArrayItem(e, 0), *t = cJSON_GetArrayItem(e, 1);
  if (cJSON_IsNumber(v) && cJSON_IsNumber(t) && (long long)t->valuedouble >= at) return (int)v->valuedouble; return r; }
void tw_set_rating(const char *id, const char *type, int r) { char im[32]; int sn, en; if (!rate_key(id, im, sizeof im, &sn, &en) || r < 0 || r > 10) return;
  cJSON *d = store_node("uRate"), *c = cJSON_IsObject(d) ? cJSON_Duplicate(d, 1) : cJSON_CreateObject(); if (!c) return; cJSON_DeleteItemFromObjectCaseSensitive(c, id);
  cJSON *e = cJSON_CreateArray(); cJSON_AddItemToArray(e, cJSON_CreateNumber(r)); cJSON_AddItemToArray(e, cJSON_CreateNumber((double)time(NULL))); cJSON_AddItemToObject(c, id, e);
  while (cJSON_GetArraySize(c) > 500) cJSON_DeleteItemFromArray(c, 0); store_set_node("uRate", c);
  int series = (type && !strcmp(type, "series")) || en > 0; mdblist_rate(im, series, sn, en, r); tw_rate(im, series, sn, en, r); }
int tw_plays(const TwPlay **out) { if (!tw_cw_on()) { *out = NULL; return 0; } merge(); *out = MG; return nmg; }
const TwPlay *tw_play_of(const char *id) { if (!tw_cw_on() || !id) return NULL; merge(); for (int i = 0; i < nmg; i++) if (!strcmp(MG[i].id, id)) return &MG[i]; return NULL; } /* (newest first: the first is the newest) */
static void on_play_deleted(int st, const unsigned char *b, size_t n, void *ud) { (void)b; (void)n; (void)ud; fprintf(stderr, "[trakt] a paused position %s (%d)\n", st == 204 || st == 200 ? "deleted" : "not deleted, hidden here", st); }
void tw_play_drop(const char *id) {
  if (!id) return; { const TwPlay *mp; int nm = mdbw_plays(&mp); long long ids[64]; int ni = 0; for (int i = 0; i < nm && ni < 64; i++) if (!strcmp(mp[i].id, id)) ids[ni++] = mp[i].pid; for (int i = 0; i < ni; i++) mdbw_play_drop(ids[i]); } /* (MDBList's: hidden here, it can't delete one) */
  if (!npb) return; cJSON *d = store_node("twPbDrop"); cJSON *c = cJSON_IsArray(d) ? cJSON_Duplicate(d, 1) : cJSON_CreateArray(); int k = 0;
  for (int i = 0; i < npb; i++) { if (strcmp(PB[i].id, id)) { PB[k++] = PB[i]; continue; }
    char path[64]; snprintf(path, sizeof path, "/sync/playback/%lld", PB[i].pid); if (scrobble_on()) scrobble_delete(path, on_play_deleted, NULL); /* (Trakt's own: gone for every app; with tracking off nothing is told to Trakt, it is only hidden here) */
    if (c) cJSON_AddItemToArray(c, cJSON_CreateNumber((double)PB[i].pid)); } /* (and never shown here again, whatever Trakt answers) */
  if (c) { while (cJSON_GetArraySize(c) > 200) cJSON_DeleteItemFromArray(c, 0); store_set_node("twPbDrop", c); }
  if (k != npb) { npb = k; ver++; } }
/* the person in use changed (profiles): what is in memory is let go and theirs read from their own file (nothing deleted) */
void tw_reload(void) { wlActs[0] = 0; gen++; data_free(D); D = NULL; finish(0); W.loaded = 0; W.needM = W.needE = W.needP = W.want = 0; ver++; free(PB); PB = NULL; npb = 0; pbActs[0] = 0; }
void tw_forget(void) { wlActs[0] = 0;
  gen++; data_free(D); D = NULL; finish(0); W.loaded = 0; W.needM = W.needE = W.needP = W.want = 0; ver++; /* (writes still out: counted down as they come back) */
  free(PB); PB = NULL; npb = 0; pbActs[0] = 0;
  char p[1200]; disk_path(p, sizeof p); remove(p); store_remove("twHide"); store_remove("twPbDrop"); }
