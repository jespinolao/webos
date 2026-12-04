#include "core/mdblist.h"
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
void mdblist_tick(void) {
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
