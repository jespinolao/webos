#define _DEFAULT_SOURCE /* (timegm) */
#include "core/mdblist.h"
#include "core/traktwatch.h"
#include "core/stremio.h"
#include "core/i18n.h"
#include "core/net.h"
#include "core/store.h"
#include "core/httpd.h"
#include "core/json.h"
#include "core/profiles.h"
#include "cJSON.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include <stdint.h>
#include <sys/stat.h>

#define API "https://api.mdblist.com"
#define QN 16

static double mono(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

/* ---- the key: the person in use's file; one saved from the phone is tried on MDBList first ---- */
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static char key[96], path[1300], phoneKey[96]; static unsigned gen, phoneGen, seenGen; static int inited; /* path, phoneKey, phoneGen: under mu */
static int key_ok(const char *k) { size_t n = strlen(k); if (n < 16 || n > 64) return 0; for (const char *p = k; *p; p++) if (!isalnum((unsigned char)*p)) return 0; return 1; }
static void strip_ws(const char *in, char *out, size_t cap) { size_t o = 0; for (; *in && o + 1 < cap; in++) if (!isspace((unsigned char)*in)) out[o++] = *in; out[o] = 0; }
static int write_file(const char *p, const char *data, size_t len) {
  char tmp[1400]; snprintf(tmp, sizeof tmp, "%s.tmp", p); FILE *f = fopen(tmp, "wb"); if (!f) return 0;
  size_t w = fwrite(data, 1, len, f); fclose(f); if (w != len) { remove(tmp); return 0; } chmod(tmp, 0600); /* (the key: this app's alone) */ return rename(tmp, p) == 0;
}
/* the phone page's Save (server thread): the key is tried on MDBList before it is kept */
static int key_from_phone(const char *raw) {
  char k[96]; strip_ws(raw, k, sizeof k); if (!key_ok(k)) return 0;
  char url[300]; snprintf(url, sizeof url, API "/user?apikey=%s", k); size_t len = 0; int st = 0; unsigned char *b = net_fetch_sync_hdr(url, NULL, &len, &st, 12000); free(b);
  if (st != 200) return 0;
  pthread_mutex_lock(&mu); char p[1300]; snprintf(p, sizeof p, "%s", path); pthread_mutex_unlock(&mu);
  if (!p[0] || !write_file(p, k, strlen(k))) return 0;
  pthread_mutex_lock(&mu); snprintf(phoneKey, sizeof phoneKey, "%s", k); phoneGen++; pthread_mutex_unlock(&mu);
  return 1;
}
static int mqn; static void mq_clear(void);
/* the person in use's key (read again when the person changes), and one saved from the phone since the last look */
static void drain(void) {
  char nm[200], p[1300]; profiles_person_file("mdblist.key", nm, sizeof nm); snprintf(p, sizeof p, "%s/%s", store_data_dir(), nm);
  if (!inited || strcmp(p, path)) {
    if (!inited) { inited = 1; httpd_set_mdblist_handler(key_from_phone); }
    pthread_mutex_lock(&mu); snprintf(path, sizeof path, "%s", p); seenGen = phoneGen; pthread_mutex_unlock(&mu); /* (a key saved for the person before is not this one's) */
    key[0] = 0; FILE *f = fopen(p, "rb"); if (f) { char t[200]; size_t n = fread(t, 1, sizeof t - 1, f); t[n] = 0; fclose(f); strip_ws(t, key, sizeof key); if (!key_ok(key)) key[0] = 0; }
    mq_clear(); gen++; if (key[0]) fprintf(stderr, "[mdblist] on\n"); }
  pthread_mutex_lock(&mu); int got = phoneGen != seenGen; if (got) { seenGen = phoneGen; snprintf(key, sizeof key, "%s", phoneKey); } pthread_mutex_unlock(&mu);
  if (got) { gen++; fprintf(stderr, "[mdblist] key saved\n"); }
}
int mdblist_on(void) { drain(); return key[0] != 0; }
unsigned mdblist_generation(void) { drain(); return gen; }
void mdblist_key_clear(void) { drain(); remove(path); key[0] = 0; mq_clear(); gen++; fprintf(stderr, "[mdblist] key removed\n"); }

/* ---- playback: a queue as Trakt's, one call out at a time; what fails is tried again a little later ---- */
typedef struct { int tries, stop; char kind[8]; char *body; double notBefore, made; } Job;
static Job MQ[QN]; static int inFlight; static unsigned qgen; /* qgen: bumps when the queue is dropped (an answer for it is ignored) */
static void mq_drop(int i) { free(MQ[i].body); memmove(&MQ[i], &MQ[i + 1], sizeof(Job) * (size_t)(mqn - i - 1)); mqn--; }
static void mq_clear(void) { while (mqn) mq_drop(0); inFlight = 0; qgen++; }
void mdblist_scrobble(const char *kind, const cJSON *trakt) {
  if (!mdblist_on() || !kind || !trakt) return; cJSON *body = cJSON_Duplicate(trakt, 1); if (!body) return;
  /* Trakt's shape in, MDBList's out: an episode's season and number go inside "show" */
  cJSON *ep = cJSON_DetachItemFromObjectCaseSensitive(body, "episode"), *sh = cJSON_GetObjectItemCaseSensitive(body, "show");
  if (ep && sh) { cJSON_AddNumberToObject(sh, "season", js_num(ep, "season", 0)); cJSON_AddNumberToObject(sh, "episode", js_num(ep, "number", 0)); } cJSON_Delete(ep);
  cJSON_AddStringToObject(body, "app_name", "Stremio Origin");
  char *t = cJSON_PrintUnformatted(body); cJSON_Delete(body); if (!t) return;
  if (mqn == QN) { int i = inFlight ? 1 : 0; if (i < mqn) mq_drop(i); } if (mqn == QN) { free(t); return; } /* full: the oldest waiting goes */
  Job *j = &MQ[mqn++]; memset(j, 0, sizeof *j); snprintf(j->kind, sizeof j->kind, "%s", kind); j->stop = !strcmp(kind, "stop"); j->body = t; j->made = mono(); }
static void on_sent(int st, const unsigned char *b, size_t n, void *ud) {
  (void)b; (void)n; if ((unsigned)(uintptr_t)ud != qgen) return; inFlight = 0; if (!mqn) return; Job *j = &MQ[0];
  if (st >= 200 && st < 300) { fprintf(stderr, "[mdblist] %s sent\n", j->kind); mq_drop(0); return; }
  if (st >= 400 && st < 500 && st != 429) { fprintf(stderr, "[mdblist] %s not taken (%d)\n", j->kind, st); mq_drop(0); return; }
  j->tries++; if (j->tries > (j->stop ? 6 : 3)) { fprintf(stderr, "[mdblist] %s given up (%d)\n", j->kind, st); mq_drop(0); return; }
  j->notBefore = mono() + (st == 429 ? 60 : 15 * j->tries); fprintf(stderr, "[mdblist] %s failed (%d): again later\n", j->kind, st); }
static void w_tick(void);
void mdblist_tick(void) {
  w_tick();
  if (!mqn || inFlight || !mdblist_on()) return; Job *j = &MQ[0]; double now = mono(); if (now < j->notBefore) return;
  if (!j->stop && now - j->made > 600) { mq_drop(0); return; } /* (a start or pause this old says nothing now; a stop still marks it) */
  char url[300]; snprintf(url, sizeof url, API "/scrobble/%s?apikey=%s", j->kind, key);
  inFlight = 1; if (!net_post_hdr_t(url, j->body, "application/json", "", 20000, on_sent, (void *)(uintptr_t)qgen)) { inFlight = 0; j->notBefore = now + 15; } }

/* ---- marks by hand: the sync API, one call ---- */
static void on_marked(int st, const unsigned char *b, size_t n, void *ud) { (void)b; (void)n;
  fprintf(stderr, "[mdblist] %s %s (%d)\n", ud ? "added to the history" : "taken off the history", st >= 200 && st < 300 ? "by hand" : "failed", st); }
void mdblist_mark(const char *id, const int *se, int n, int on) {
  if (!mdblist_on() || !id || (se && n <= 0)) return; cJSON *ids = cJSON_CreateObject();
  if (!strncmp(id, "tt", 2) && id[2] >= '0' && id[2] <= '9') { char t[24]; size_t k = 0; while (id[k] && id[k] != ':' && k + 1 < sizeof t) { t[k] = id[k]; k++; } t[k] = 0; cJSON_AddStringToObject(ids, "imdb", t); }
  else if (!strncmp(id, "tmdb:", 5) && atoi(id + 5) > 0) cJSON_AddNumberToObject(ids, "tmdb", atoi(id + 5));
  else if (!strncmp(id, "tvdb:", 5) && atoi(id + 5) > 0) cJSON_AddNumberToObject(ids, "tvdb", atoi(id + 5));
  else { cJSON_Delete(ids); return; } /* (anime catalogs' own ids, channels: MDBList can't tell what they are) */
  cJSON *body = cJSON_CreateObject();
  if (!se) { cJSON *a = cJSON_AddArrayToObject(body, "movies"), *m = cJSON_CreateObject(); cJSON_AddItemToObject(m, "ids", ids); cJSON_AddItemToArray(a, m); }
  else { cJSON *a = cJSON_AddArrayToObject(body, "shows"), *sh = cJSON_CreateObject(); cJSON_AddItemToObject(sh, "ids", ids); cJSON *ss = cJSON_AddArrayToObject(sh, "seasons"); cJSON_AddItemToArray(a, sh);
    for (int i = 0; i < n; i++) { if (se[2 * i] < 0 || se[2 * i + 1] < 0) continue; cJSON *sn = NULL, *x; cJSON_ArrayForEach(x, ss) if ((int)js_num(x, "number", -1) == se[2 * i]) { sn = x; break; }
      if (!sn) { sn = cJSON_CreateObject(); cJSON_AddNumberToObject(sn, "number", se[2 * i]); cJSON_AddArrayToObject(sn, "episodes"); cJSON_AddItemToArray(ss, sn); }
      cJSON *e = cJSON_CreateObject(); cJSON_AddNumberToObject(e, "number", se[2 * i + 1]); cJSON_AddItemToArray(cJSON_GetObjectItemCaseSensitive(sn, "episodes"), e); } }
  char *t = cJSON_PrintUnformatted(body); cJSON_Delete(body); if (!t) return;
  char url[300]; snprintf(url, sizeof url, API "/sync/watched%s?apikey=%s", on ? "" : "/remove", key);
  net_post_hdr_t(url, t, "application/json", "", 20000, on_marked, on ? (void *)1 : NULL); free(t); }

/* ---- read back (this fork): what the account has watched and its paused positions ---- */
extern int player_open(void); extern double app_now(void); extern void plat_thread_background(int nice);
#define W_EVERY 900.0
#define W_AFTER 5.0
#define W_PAGE 1000
#define W_MAXPAGES 40
typedef struct { char id[16]; int kind; unsigned k; long long at; } WR;   /* kind 0 a film, 1 an episode (k = season << 16 | number), 2 a whole season (k = season) */
typedef struct { WR *r; int n; } WD;                                     /* sorted by id, kind, k */
typedef struct { char id[32]; int r; } RR;                               /* a rating of the account's: a film or a show ("tt1"), an episode ("tt1:1:5"), 1-10 */
static WD *WM; static TwPlay *WP; static RR *WRt; static int nwp, nwr; static unsigned wver = 1, wgen; static struct { int loaded, busy, wasOpen, writes; double nextAt; long long rAt; char wacts[160], pacts[160], racts[64]; } WS;
static long long iso_t(const char *s) { struct tm t; memset(&t, 0, sizeof t);
  if (!s || sscanf(s, "%d-%d-%dT%d:%d:%d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec) != 6) return 0;
  t.tm_year -= 1900; t.tm_mon -= 1; return (long long)timegm(&t); }
static int is_tt(const char *id) { return id && id[0] == 't' && id[1] == 't' && id[2] >= '0' && id[2] <= '9' && strlen(id) < 16; }
static int cmp_wr(const void *a, const void *b) { const WR *x = a, *y = b; int c = strcmp(x->id, y->id); if (c) return c; if (x->kind != y->kind) return x->kind - y->kind; return x->k < y->k ? -1 : x->k > y->k; }
static void wd_free(WD *d) { if (d) { free(d->r); free(d); } }
typedef struct { WR *r; int n, cap; } WB;
static void wb_add(WB *b, const char *id, int kind, unsigned k, long long at) { if (!is_tt(id)) return;
  if (b->n == b->cap) { int c = b->cap ? b->cap * 2 : 512; WR *r = realloc(b->r, sizeof *r * (size_t)c); if (!r) return; b->r = r; b->cap = c; }
  WR *o = &b->r[b->n++]; snprintf(o->id, sizeof o->id, "%s", id); o->kind = kind; o->k = k; o->at = at; }
/* one page of /sync/watched: films, episodes (with their show), whole seasons (with their show) */
static void wb_page(WB *b, const cJSON *j) { const cJSON *e;
  cJSON_ArrayForEach(e, js_arr(j, "movies")) wb_add(b, js_str(js_obj(js_obj(e, "movie"), "ids"), "imdb", ""), 0, 0, iso_t(js_str(e, "last_watched_at", "")));
  cJSON_ArrayForEach(e, js_arr(j, "episodes")) { const cJSON *ep = js_obj(e, "episode"); int sn = (int)js_num(ep, "season", -1), en = (int)js_num(ep, "number", -1); if (sn < 0 || en < 0 || sn > 0xffff || en > 0xffff) continue;
    wb_add(b, js_str(js_obj(js_obj(ep, "show"), "ids"), "imdb", ""), 1, (unsigned)sn << 16 | (unsigned)en, iso_t(js_str(e, "last_watched_at", ""))); }
  cJSON_ArrayForEach(e, js_arr(j, "seasons")) { const cJSON *se = js_obj(e, "season"); int sn = (int)js_num(se, "number", -1); if (sn < 0 || sn > 0xffff) continue;
    wb_add(b, js_str(js_obj(js_obj(se, "show"), "ids"), "imdb", ""), 2, (unsigned)sn, iso_t(js_str(e, "last_watched_at", ""))); } }
static WD *wb_done(WB *b) { WD *d = calloc(1, sizeof *d); if (!d) { free(b->r); return NULL; } d->r = b->r; d->n = b->n; if (d->n) qsort(d->r, (size_t)d->n, sizeof *d->r, cmp_wr); return d; }
/* the disk copy: {"w": last activities, "r": [[id, kind, k, at], ...]} */
static char *wd_json(const WD *d, const char *acts) { cJSON *o = cJSON_CreateObject(), *a; cJSON_AddStringToObject(o, "w", acts); a = cJSON_AddArrayToObject(o, "r");
  for (int i = 0; i < d->n; i++) { cJSON *e = cJSON_CreateArray(); cJSON_AddItemToArray(e, cJSON_CreateString(d->r[i].id)); cJSON_AddItemToArray(e, cJSON_CreateNumber(d->r[i].kind)); cJSON_AddItemToArray(e, cJSON_CreateNumber(d->r[i].k)); cJSON_AddItemToArray(e, cJSON_CreateNumber((double)d->r[i].at)); cJSON_AddItemToArray(a, e); }
  char *t = cJSON_PrintUnformatted(o); cJSON_Delete(o); return t; }
static TwPlay *plays_of(const cJSON *j, int *n) { /* /sync/playback, as Trakt's */
  int cap = cJSON_GetArraySize(j); TwPlay *p = calloc(cap ? (size_t)cap : 1, sizeof *p); *n = 0; if (!p) return NULL; const cJSON *e;
  cJSON_ArrayForEach(e, j) { double pr = js_numstr(e, "progress", 0); if (pr <= 0 || pr >= 100) continue;
    int ep = !strcmp(js_str(e, "type", ""), "episode"); const cJSON *m = js_obj(e, ep ? "show" : "movie"); const char *id = js_str(js_obj(m, "ids"), "imdb", ""); if (!is_tt(id)) continue;
    TwPlay *o = &p[*n]; o->pid = (long long)js_num(e, "id", 0); snprintf(o->id, sizeof o->id, "%s", id); snprintf(o->title, sizeof o->title, "%s", js_str(m, "title", "")); o->pct = (float)(pr / 100); o->at = iso_t(js_str(e, "paused_at", js_str(e, "updated_at", "")));
    if (ep) { const cJSON *x = js_obj(e, "episode"); int sn = (int)js_num(x, "season", -1), en = (int)js_num(x, "number", -1); if (sn < 0 || en < 0) continue; snprintf(o->vid, sizeof o->vid, "%s:%d:%d", id, sn, en); snprintf(o->type, sizeof o->type, "series"); }
    else { snprintf(o->vid, sizeof o->vid, "%s", id); snprintf(o->type, sizeof o->type, "movie"); }
    (*n)++; }
  return p; }
typedef struct { int disk; unsigned gen; char key[96], path[1300], wacts[160], pacts[160], nw[160], np[160], racts[64], nr[64]; int ok, haveW, haveP, haveR, np_n, nr_n; long long rAt; WD *d; TwPlay *p; RR *rr; } WJob;
static int cmp_rr(const void *a, const void *b) { return strcmp(((const RR *)a)->id, ((const RR *)b)->id); }
/* /sync/ratings, every page: the films', shows' and (this fork) episodes' (as "tt1:season:episode"; seasons' are not shown here) */
static cJSON *get_json(const char *url);
static RR *ratings_read(const char *key, int *n) { char url[600], cur[300] = ""; int cap = 0; RR *r = NULL; *n = 0;
  for (int pg = 0; pg < 20; pg++) { snprintf(url, sizeof url, API "/sync/ratings?apikey=%s&limit=1000%s%s", key, cur[0] ? "&cursor=" : "", cur); cJSON *j = get_json(url); if (!j) { free(r); return NULL; }
    for (int s = 0; s < 2; s++) { const cJSON *e; cJSON_ArrayForEach(e, js_arr(j, s ? "shows" : "movies")) { const char *id = js_str(js_obj(js_obj(e, s ? "show" : "movie"), "ids"), "imdb", ""); int v = (int)js_num(e, "rating", 0); if (!is_tt(id) || v < 1 || v > 10) continue;
      if (*n == cap) { int c = cap ? cap * 2 : 128; RR *q = realloc(r, sizeof *q * (size_t)c); if (!q) break; r = q; cap = c; } snprintf(r[*n].id, sizeof r[*n].id, "%s", id); r[*n].r = v; (*n)++; } }
    { const cJSON *e; cJSON_ArrayForEach(e, js_arr(j, "episodes")) { const cJSON *x = js_obj(e, "episode"); const char *id = js_str(js_obj(js_obj(x, "show"), "ids"), "imdb", ""); if (!*id) id = js_str(js_obj(js_obj(e, "show"), "ids"), "imdb", "");
      int v = (int)js_num(e, "rating", 0), sn = (int)js_num(x, "season", -1), en = (int)js_num(x, "number", -1); if (!is_tt(id) || v < 1 || v > 10 || sn < 0 || en < 0) continue;
      if (*n == cap) { int c = cap ? cap * 2 : 128; RR *q = realloc(r, sizeof *q * (size_t)c); if (!q) break; r = q; cap = c; } snprintf(r[*n].id, sizeof r[*n].id, "%s:%d:%d", id, sn, en); r[*n].r = v; (*n)++; } }
    const cJSON *pgn = js_obj(j, "pagination"); int more = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(pgn, "has_more")); snprintf(cur, sizeof cur, "%s", js_str(pgn, "next_cursor", "")); cJSON_Delete(j); if (!more || !cur[0]) break; }
  if (!r) r = calloc(1, sizeof *r); if (*n) qsort(r, (size_t)*n, sizeof *r, cmp_rr); return r; }
static cJSON *get_json(const char *url) { size_t len = 0; int st = 0; unsigned char *b = net_fetch_sync_hdr(url, NULL, &len, &st, 30000); cJSON *j = st == 200 && b ? cJSON_Parse((const char *)b) : NULL; free(b); return j; }
static void w_done(int st, const unsigned char *b, size_t n, void *ud);
static void *w_run(void *a) { WJob *k = a; plat_thread_background(5); char url[600];
  if (k->disk) { FILE *f = fopen(k->path, "rb"); if (f) { fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
      if (n > 0 && n < (24L << 20)) { char *t = malloc((size_t)n + 1); if (t && fread(t, 1, (size_t)n, f) == (size_t)n) { t[n] = 0; cJSON *j = cJSON_Parse(t);
          if (j) { WB b = { 0 }; const cJSON *e; cJSON_ArrayForEach(e, js_arr(j, "r")) { const cJSON *id = cJSON_GetArrayItem(e, 0); if (cJSON_IsString(id)) wb_add(&b, id->valuestring, (int)cJSON_GetArrayItem(e, 1)->valuedouble, (unsigned)cJSON_GetArrayItem(e, 2)->valuedouble, (long long)cJSON_GetArrayItem(e, 3)->valuedouble); }
            k->d = wb_done(&b); snprintf(k->nw, sizeof k->nw, "%s", js_str(j, "w", "")); k->haveW = k->d != NULL; } cJSON_Delete(j); } free(t); } fclose(f); }
    net_file("", w_done, k); return NULL; }
  snprintf(url, sizeof url, API "/sync/last_activities?apikey=%s", k->key); cJSON *a2 = get_json(url);
  if (a2) { k->ok = 1;
    snprintf(k->nw, sizeof k->nw, "%s|%s|%s", js_str(a2, "watched_at", ""), js_str(a2, "episode_watched_at", ""), js_str(a2, "season_watched_at", ""));
    snprintf(k->np, sizeof k->np, "%s|%s", js_str(a2, "paused_at", ""), js_str(a2, "episode_paused_at", "")); snprintf(k->nr, sizeof k->nr, "%s", js_str(a2, "rated_at", "")); cJSON_Delete(a2);
    if (strcmp(k->nw, k->wacts)) { WB b = { 0 }; char cur[300] = ""; int ok = 1;
      for (int pg = 0; pg < W_MAXPAGES; pg++) { snprintf(url, sizeof url, API "/sync/watched?apikey=%s&limit=%d%s%s", k->key, W_PAGE, cur[0] ? "&cursor=" : "", cur); cJSON *j = get_json(url); if (!j) { ok = 0; break; }
        wb_page(&b, j); const cJSON *pgn = js_obj(j, "pagination"); int more = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(pgn, "has_more")); snprintf(cur, sizeof cur, "%s", js_str(pgn, "next_cursor", "")); cJSON_Delete(j);
        if (!more || !cur[0]) break; }
      if (ok) { k->d = wb_done(&b); k->haveW = k->d != NULL;
        char *t = k->d ? wd_json(k->d, k->nw) : NULL; if (t) { char tmp[1400]; snprintf(tmp, sizeof tmp, "%s.tmp", k->path); FILE *f = fopen(tmp, "wb"); size_t len = strlen(t);
          if (f) { size_t w = fwrite(t, 1, len, f); fclose(f); if (w == len) rename(tmp, k->path); else remove(tmp); } free(t); } }
      else free(b.r); }
    if (strcmp(k->np, k->pacts)) { snprintf(url, sizeof url, API "/sync/playback?apikey=%s&limit=100", k->key); cJSON *j = get_json(url); if (cJSON_IsArray(j)) { k->p = plays_of(j, &k->np_n); k->haveP = 1; } cJSON_Delete(j); }
    if (strcmp(k->nr, k->racts)) { k->rAt = (long long)time(NULL); k->rr = ratings_read(k->key, &k->nr_n); k->haveR = k->rr != NULL; } }
  net_file("", w_done, k); return NULL; }
static void w_start(WJob *k) { pthread_t t; if (pthread_create(&t, NULL, w_run, k) == 0) { pthread_detach(t); return; } w_run(k); }
static int pb_dropped(long long pid) { const cJSON *d = store_node("mdbPbDrop"), *e; if (cJSON_IsArray(d)) cJSON_ArrayForEach(e, d) if (cJSON_IsNumber(e) && (long long)e->valuedouble == pid) return 1; return 0; }
static int cmp_play(const void *a, const void *b) { long long x = ((const TwPlay *)a)->at, y = ((const TwPlay *)b)->at; return x < y ? 1 : x > y ? -1 : 0; }
static void w_done(int st, const unsigned char *b, size_t n, void *ud) { (void)st; (void)b; (void)n; WJob *k = ud;
  if (!k->disk) WS.busy = 0; else WS.writes = 0;
  if (k->gen != wgen) { wd_free(k->d); free(k->p); free(k->rr); free(k); return; } /* (another key or person meanwhile) */
  if (k->haveW && (!k->disk || !WM)) { wd_free(WM); WM = k->d; k->d = NULL; snprintf(WS.wacts, sizeof WS.wacts, "%s", k->nw); wver++; fprintf(stderr, "[mdblist] watched%s: %d entries\n", k->disk ? ", kept" : "", WM->n); }
  if (k->haveP) { int m = 0; for (int i = 0; i < k->np_n; i++) if (!pb_dropped(k->p[i].pid)) k->p[m++] = k->p[i]; qsort(k->p, (size_t)m, sizeof *k->p, cmp_play);
    free(WP); WP = k->p; k->p = NULL; nwp = m; snprintf(WS.pacts, sizeof WS.pacts, "%s", k->np); wver++; fprintf(stderr, "[mdblist] %d paused position(s)\n", m); }
  if (!k->disk && !k->ok && st) fprintf(stderr, "[mdblist] last activities not read\n");
  if (k->haveR) { free(WRt); WRt = k->rr; k->rr = NULL; nwr = k->nr_n; WS.rAt = k->rAt; snprintf(WS.racts, sizeof WS.racts, "%s", k->nr); wver++; fprintf(stderr, "[mdblist] %d rating(s)\n", nwr); }
  wd_free(k->d); free(k->p); free(k->rr); free(k); }
static void w_path(char *p, size_t cap) { char nm[200]; profiles_person_file("mdblist-watched.json", nm, sizeof nm); snprintf(p, cap, "%s/%s", store_data_dir(), nm); }
static void w_sync(void) { /* another key or person: what was read goes */
  unsigned g = mdblist_generation(); if (g == wgen) return; wgen = g; wd_free(WM); WM = NULL; free(WP); WP = NULL; nwp = 0; free(WRt); WRt = NULL; nwr = 0; memset(&WS, 0, sizeof WS); wver++; }
static void w_tick(void) {
  w_sync(); if (!key[0]) return; double now = app_now();
  if (!WS.loaded) { WS.loaded = 1; WS.nextAt = now + 6; WJob *k = calloc(1, sizeof *k); if (k) { k->disk = 1; k->gen = wgen; w_path(k->path, sizeof k->path); WS.writes = 1; w_start(k); } return; }
  int open = player_open(); if (WS.wasOpen && !open) WS.nextAt = now + W_AFTER; WS.wasOpen = open;
  if (WS.busy || WS.writes || open || now < WS.nextAt) return;
  WS.nextAt = now + W_EVERY; WJob *k = calloc(1, sizeof *k); if (!k) return; k->gen = wgen; snprintf(k->key, sizeof k->key, "%s", key); w_path(k->path, sizeof k->path);
  snprintf(k->wacts, sizeof k->wacts, "%s", WM ? WS.wacts : ""); snprintf(k->pacts, sizeof k->pacts, "%s", WS.pacts); snprintf(k->racts, sizeof k->racts, "%s", WRt ? WS.racts : ""); WS.busy = 1; w_start(k); }
void mdbw_check_soon(void) { double now = app_now(); if (WS.nextAt > now + 1) WS.nextAt = now + 1; }
int mdbw_on(void) { return key[0] != 0; }
unsigned mdbw_ver(void) { return wver + (key[0] ? 1u : 0u); }
static const WR *w_find(const char *id, int kind, unsigned k) { if (!WM || !WM->n || !is_tt(id)) return NULL; WR q; memset(&q, 0, sizeof q); snprintf(q.id, sizeof q.id, "%s", id); q.kind = kind; q.k = k; return bsearch(&q, WM->r, (size_t)WM->n, sizeof q, cmp_wr); }
long long mdbw_movie(const char *id) { if (!key[0]) return 0; const WR *r = w_find(id, 0, 0); return r ? (r->at > 0 ? r->at : 1) : 0; }
int mdbw_show(const char *id) { if (!key[0] || !WM || !is_tt(id)) return 0; /* (the first entry of that id: the array is sorted by id) */
  int lo = 0, hi = WM->n; while (lo < hi) { int m = (lo + hi) / 2; if (strcmp(WM->r[m].id, id) < 0) lo = m + 1; else hi = m; } return lo < WM->n && !strcmp(WM->r[lo].id, id) && WM->r[lo].kind > 0; }
/* a season's own entry: MDBList makes it with the first episode watched of that season, dated then: "something of it",
   never all of it. It stands for the season's episodes only while none of them has an entry (marked whole on the website) */
static int season_eps(const char *id, unsigned season) { WR q; memset(&q, 0, sizeof q); snprintf(q.id, sizeof q.id, "%s", id); q.kind = 1; q.k = season << 16;
  int lo = 0, hi = WM->n; while (lo < hi) { int m = (lo + hi) / 2; if (cmp_wr(&WM->r[m], &q) < 0) lo = m + 1; else hi = m; } return lo < WM->n && !strcmp(WM->r[lo].id, id) && WM->r[lo].kind == 1 && WM->r[lo].k >> 16 == season; }
long long mdbw_ep(const char *id, int season, int episode) { if (!key[0] || season < 0 || episode < 0) return -1;
  const WR *r = w_find(id, 1, (unsigned)season << 16 | (unsigned)episode); if (r) return r->at; r = w_find(id, 2, (unsigned)season); return r && !season_eps(id, (unsigned)season) ? r->at : -1; }
int mdbw_rating(const char *id, long long *at) { *at = key[0] && WRt ? WS.rAt : 0; if (!*at || !nwr || !id || strncmp(id, "tt", 2) || strlen(id) >= sizeof(((RR *)0)->id)) return 0; RR q; snprintf(q.id, sizeof q.id, "%s", id); const RR *r = bsearch(&q, WRt, (size_t)nwr, sizeof q, cmp_rr); return r ? r->r : 0; }
int mdbw_plays(const TwPlay **out) { *out = WP; return key[0] ? nwp : 0; } /* (these are asked often, per card: the key as last read, the tick reads it again) */
void mdbw_play_drop(long long pid) {
  cJSON *d = store_node("mdbPbDrop"); cJSON *c = cJSON_IsArray(d) ? cJSON_Duplicate(d, 1) : cJSON_CreateArray(); if (!c) return; cJSON_AddItemToArray(c, cJSON_CreateNumber((double)pid));
  while (cJSON_GetArraySize(c) > 200) cJSON_DeleteItemFromArray(c, 0); store_set_node("mdbPbDrop", c);
  int m = 0; for (int i = 0; i < nwp; i++) if (WP[i].pid != pid) WP[m++] = WP[i]; if (m != nwp) { nwp = m; wver++; } }

/* ---- Home's rows (this fork): the MDBList Watchlist, films and series, as an addon's catalog ---- */
#define RPFX "mdblist:"
int mdbrows_is(const char *url) { return url && !strncmp(url, RPFX, strlen(RPFX)); }
int mdbrows_defs(CatalogDef *out, int max) {
  if (!mdblist_on()) return 0; int n = 0; static const char *TP[2] = { "movie", "series" };
  for (int i = 0; i < 2 && n < max; i++) { CatalogDef *d = &out[n++]; memset(d, 0, sizeof *d);
    snprintf(d->title, sizeof d->title, "MDBList Watchlist \xc2\xb7 %s", T(i ? "Series" : "Movies")); snprintf(d->type, sizeof d->type, "%s", TP[i]);
    snprintf(d->path, sizeof d->path, RPFX "w/%s", TP[i]); snprintf(d->url, sizeof d->url, "%s", d->path); snprintf(d->key, sizeof d->key, "mdblist_w%c", TP[i][0]); }
  return n; }
typedef struct { NetCb cb; void *ud; int series; } RAsk;
static void on_rows(int st, const unsigned char *b, size_t n, void *ud) { (void)n; RAsk *k = ud; cJSON *j = st == 200 ? cJSON_Parse((const char *)b) : NULL;
  const cJSON *arr = js_arr(j, k->series ? "shows" : "movies");
  if (!cJSON_IsArray(arr)) { cJSON_Delete(j); k->cb(st == 200 ? 502 : st, NULL, 0, k->ud); free(k); return; }
  cJSON *o = cJSON_CreateObject(), *metas = cJSON_AddArrayToObject(o, "metas"); cJSON_AddNumberToObject(o, "cacheMaxAge", 300); const cJSON *e; int got = 0;
  cJSON_ArrayForEach(e, arr) { if (got >= 100) break; const cJSON *ids = js_obj(e, "ids"); const char *im = js_str(ids, "imdb", ""); char id[32];
    if (is_tt(im)) snprintf(id, sizeof id, "%s", im); else if (js_num(ids, "tmdb", 0) > 0) snprintf(id, sizeof id, "tmdb:%d", (int)js_num(ids, "tmdb", 0)); else continue; /* (no IMDb id: TMDB's, as the metadata addons take) */
    cJSON *mt = cJSON_CreateObject(); cJSON_AddStringToObject(mt, "id", id); cJSON_AddStringToObject(mt, "type", k->series ? "series" : "movie"); cJSON_AddStringToObject(mt, "name", js_str(e, "title", ""));
    int y = (int)js_num(e, "release_year", 0); if (y > 1800) { char ys[8]; snprintf(ys, sizeof ys, "%d", y); cJSON_AddStringToObject(mt, "releaseInfo", ys); }
    cJSON_AddItemToArray(metas, mt); got++; }
  cJSON_Delete(j); char *s2 = cJSON_PrintUnformatted(o); cJSON_Delete(o);
  k->cb(200, (const unsigned char *)(s2 ? s2 : "{\"metas\":[]}"), s2 ? strlen(s2) : 12, k->ud); free(s2); free(k); }
void mdbrows_fetch(const char *url, NetCb cb, void *ud) {
  const char *p = mdbrows_is(url) ? url + strlen(RPFX) : ""; int series = !strcmp(p, "w/series"); if ((!series && strcmp(p, "w/movie")) || !mdblist_on()) { cb(404, NULL, 0, ud); return; }
  RAsk *k = calloc(1, sizeof *k); if (!k) { cb(0, NULL, 0, ud); return; } k->cb = cb; k->ud = ud; k->series = series;
  char u[300]; snprintf(u, sizeof u, API "/watchlist/items?apikey=%s&limit=100&sort=added&order=desc", key);
  if (!net_get(u, on_rows, k)) { free(k); cb(0, NULL, 0, ud); } }

/* ---- a rating (this fork): the app's marks as MDBList ratings (rating 0: taken away) ---- */
static void on_rated(int st, const unsigned char *b, size_t n, void *ud) { (void)b; (void)n; fprintf(stderr, "[mdblist] rating %s (%d)\n", ud ? "set" : "removed", st); }
void mdblist_rate(const char *id, int series, int season, int episode, int rating) {
  if (!mdblist_on() || !is_tt(id)) return; cJSON *o = cJSON_CreateObject(), *a = cJSON_AddArrayToObject(o, series ? "shows" : "movies"), *e = cJSON_CreateObject(), *ids = cJSON_AddObjectToObject(e, "ids");
  cJSON_AddStringToObject(ids, "imdb", id); cJSON *r = e; /* (an episode: under its show, by season and number) */
  if (series && season >= 0 && episode > 0) { cJSON *ss = cJSON_AddArrayToObject(e, "seasons"), *sn = cJSON_CreateObject(); cJSON_AddNumberToObject(sn, "number", season); cJSON *es = cJSON_AddArrayToObject(sn, "episodes"); r = cJSON_CreateObject(); cJSON_AddNumberToObject(r, "number", episode); cJSON_AddItemToArray(es, r); cJSON_AddItemToArray(ss, sn); }
  if (rating > 0) cJSON_AddNumberToObject(r, "rating", rating); cJSON_AddItemToArray(a, e);
  char *t = cJSON_PrintUnformatted(o); cJSON_Delete(o); if (!t) return; char url[300]; snprintf(url, sizeof url, API "/sync/ratings%s?apikey=%s", rating > 0 ? "" : "/remove", key);
  net_post_hdr_t(url, t, "application/json", "", 20000, on_rated, rating > 0 ? (void *)1 : NULL); free(t); }
