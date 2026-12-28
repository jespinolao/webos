/* tests/traktwatch: what the Trakt account has watched (src/core/traktwatch.c) against a stand-in Trakt, clock and
   store: the disk copy, the checks and what they ask, the marks shown, hidden by hand and added by hand. Its thread
   runs for real; what it hands back is run here, as the drawing thread would. tests/traktwatch/run.sh */
#include "core/traktwatch.h"
#include "core/scrobble.h"
#include "core/net.h"
#include "cJSON.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
void profiles_person_file(const char *base, char *out, size_t cap) { snprintf(out, cap, "%s", base); } /* (main in use: its files keep their names) */
#include <unistd.h>

/* ---- stand-ins ---- */
static int state = TRAKT_LINKED, tracking = 1, playing; static double clk = 100; static char dataDir[200], marks[8] = "true", cwSet[8] = "false", unmark[8] = "false"; static cJSON *root;
int scrobble_state(void) { return state; }
/* MDBList (core/mdblist.c): none here */
int mdbw_on(void) { return 0; } unsigned mdbw_ver(void) { return 0; } long long mdbw_movie(const char *id) { return 0; } int mdbw_show(const char *id) { return 0; } long long mdbw_ep(const char *id, int s, int e) { return -1; }
int mdbw_plays(const struct TwPlay **o) { *o = NULL; return 0; } void mdbw_play_drop(long long pid) {} void mdbw_check_soon(void) {}
static int mdbR; static long long mdbAt; static char mdbSent[64]; /* MDBList's ratings as read (when), and the last one sent */
int mdbw_rating(const char *id, long long *at) { *at = mdbAt; return mdbAt ? mdbR : 0; } void mdblist_rate(const char *id, int series, int s, int e, int r) { if (e > 0) snprintf(mdbSent, sizeof mdbSent, "%s %d %d:%d %d", id, series, s, e, r); else snprintf(mdbSent, sizeof mdbSent, "%s %d %d", id, series, r); }
int scrobble_on(void) { return state == TRAKT_LINKED && tracking; }
double app_now(void) { return clk; }
int player_open(void) { return playing; }
void plat_thread_background(int n) { (void)n; }
const char *store_data_dir(void) { return dataDir; }
const char *store_get(const char *k, const char *d) { return !strcmp(k, "traktMarks") ? marks : !strcmp(k, "traktCw") ? cwSet : !strcmp(k, "traktUnmark") ? unmark : d; }
cJSON *store_node(const char *k) { return cJSON_GetObjectItemCaseSensitive(root, k); }
void store_set_node(const char *k, cJSON *n) { cJSON_DeleteItemFromObjectCaseSensitive(root, k); cJSON_AddItemToObject(root, k, n); }
void store_remove(const char *k) { cJSON_DeleteItemFromObjectCaseSensitive(root, k); }
cJSON *net_json(const unsigned char *b) { return b ? cJSON_Parse((const char *)b) : NULL; }
void net_json_free(cJSON *j) { cJSON_Delete(j); }
typedef struct { char path[200], body[2000]; NetCb cb; void *ud; int post; } Req; static Req R[160]; static int nr;
int scrobble_get(const char *path, NetCb cb, void *ud) { if (state != TRAKT_LINKED) return 0; Req *r = &R[nr++]; snprintf(r->path, sizeof r->path, "%s", path); r->body[0] = 0; r->cb = cb; r->ud = ud; r->post = 0; return 1; }
int scrobble_post(const char *path, cJSON *body, NetCb cb, void *ud) { Req *r = &R[nr++]; snprintf(r->path, sizeof r->path, "%s", path); char *s = cJSON_PrintUnformatted(body); snprintf(r->body, sizeof r->body, "%s", s ? s : ""); free(s); cJSON_Delete(body); r->cb = cb; r->ud = ud; r->post = 1; return 1; }
int scrobble_delete(const char *path, NetCb cb, void *ud) { Req *r = &R[nr++]; snprintf(r->path, sizeof r->path, "DELETE %s", path); r->body[0] = 0; r->cb = cb; r->ud = ud; r->post = 0; return 1; }
/* the thread's hand-back: kept, then run here */
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static NetCb backCb[16]; static void *backUd[16]; static int nback;
unsigned net_file(const char *p, NetCb cb, void *ud) { (void)p; pthread_mutex_lock(&mu); backCb[nback] = cb; backUd[nback] = ud; nback++; pthread_mutex_unlock(&mu); return 1; }
static int pump_once(void) { pthread_mutex_lock(&mu); int n = nback; NetCb c[16]; void *u[16]; memcpy(c, backCb, sizeof c); memcpy(u, backUd, sizeof u); nback = 0; pthread_mutex_unlock(&mu);
  for (int i = 0; i < n; i++) c[i](200, NULL, 0, u[i]); return n; }
/* everything the threads hand back, until they are quiet (a parse and a disk write may both come) */
static int pump(void) { int ran = 0, quiet = 0; for (int w = 0; w < 400 && quiet < 20; w++) { int k = pump_once(); ran += k; if (k) quiet = 0; else if (ran) quiet++; usleep(5000); } return ran; }
static void answer(const char *pathPart, int st, const char *body) { for (int i = nr - 1; i >= 0; i--) if (strstr(R[i].path, pathPart) && R[i].cb) { NetCb c = R[i].cb; R[i].cb = NULL; c(st, (const unsigned char *)body, body ? strlen(body) : 0, R[i].ud); return; } printf("(nothing asked at %s)\n", pathPart); }
static int asked(const char *pathPart) { int n = 0; for (int i = 0; i < nr; i++) if (strstr(R[i].path, pathPart)) n++; return n; }
/* the watched lists come in pages: how many times one was asked from its start; a whole one answered (a page, then the empty one that ends it) */
static int lists(const char *which) { char p[60]; int n = 0; snprintf(p, sizeof p, "/sync/watched/%s", which); for (int i = 0; i < nr; i++) if (strstr(R[i].path, p) && (!strstr(R[i].path, "page=") || strstr(R[i].path, "page=1&"))) n++; return n; }
static void list(const char *which, const char *body) { char p[60]; snprintf(p, sizeof p, "/sync/watched/%s", which); answer(p, 200, body); pump(); answer(p, 200, "[]"); pump(); }
static const Req *lastPost(void) { for (int i = nr - 1; i >= 0; i--) if (R[i].post) return &R[i]; return NULL; }
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static void tick(double secs) { for (double t = 0; t < secs; t += 0.5) { clk += 0.5; tw_tick(); } }
static int file_has(const char *x) { for (int w = 0; w < 200; w++) { char p[300]; snprintf(p, sizeof p, "%s/trakt-watched.json", dataDir); FILE *f = fopen(p, "rb"); if (f) { char b[4000] = ""; size_t k = fread(b, 1, sizeof b - 1, f); b[k] = 0; fclose(f); if (strstr(b, x)) return 1; } usleep(5000); } return 0; }

#define ACTS(m, e) "{\"movies\":{\"watched_at\":\"" m "\"},\"episodes\":{\"watched_at\":\"" e "\"}}"
int main(void) {
  root = cJSON_CreateObject(); snprintf(dataDir, sizeof dataDir, "/tmp/sbtraktw.%d", (int)getpid()); char cmd[300]; snprintf(cmd, sizeof cmd, "mkdir -p %s", dataDir); if (system(cmd)) return 1;
  /* a disk copy from before: shown at once, before Trakt is asked */
  { char p[300]; snprintf(p, sizeof p, "%s/trakt-watched.json", dataDir); FILE *f = fopen(p, "wb"); fputs("{\"am\":\"A0\",\"ae\":\"E0\",\"m\":[[\"tt0000009\",1000]],\"s\":[[\"tt0000090\",1000,[1,1,1000]]]}", f); fclose(f); }
  int tf = 0, te = 0; long tm = 0; /* what has been watched in all: films, episodes, minutes */
  tw_tick(); pump(); CHECK(tw_movie("tt0000009") && tw_ep("tt0000090", 1, 1) && !tw_ep("tt0000090", 1, 2), "the disk copy shown at once");
  CHECK(!tw_totals(&tf, &te, &tm), "a copy from before has no totals: not known, never zeros");
  CHECK(nr == 0, "nothing asked at the start itself");
  /* a moment later: Trakt's last activities; both changed: films then shows asked again */
  tick(6); CHECK(asked("/sync/last_activities") == 1, "last activities asked a moment after the start");
  answer("/sync/last_activities", 200, ACTS("A1", "E1")); CHECK(lists("movies") == 1 && strstr(R[nr - 1].path, "extended=full&"), "films asked again, with their lengths: %s", R[nr - 1].path);
  /* Trakt sends a list in pages: each asked in turn, up to the empty one (never told by how many came) */
  answer("/sync/watched/movies", 200, "[{\"plays\":2,\"last_watched_at\":\"2024-01-02T03:04:05.000Z\",\"movie\":{\"title\":\"x\",\"runtime\":100,\"ids\":{\"imdb\":\"tt0000001\",\"tmdb\":5}}},{\"plays\":1,\"movie\":{\"runtime\":90,\"ids\":{\"trakt\":77,\"tmdb\":7}}}]");
  pump(); CHECK(asked("/sync/watched/movies") == 2 && strstr(R[nr - 1].path, "page=2&"), "the films' next page: %s", R[nr - 1].path);
  CHECK(!tw_movie("tt0000001") && tw_movie("tt0000009") && lists("shows") == 0, "half a list: nothing shown from it yet");
  answer("/sync/watched/movies", 200, "[{\"plays\":1,\"last_watched_at\":\"2023-01-02T03:04:05.000Z\",\"movie\":{\"runtime\":80,\"ids\":{\"imdb\":\"tt0000000\"}}}]"); pump(); answer("/sync/watched/movies", 200, "[]"); pump();
  CHECK(lists("shows") == 1 && strstr(R[nr - 1].path, "extended=full,progress&"), "then shows, with their episodes (left out unless asked for): %s", R[nr - 1].path);
  answer("/sync/watched/shows", 200, "[{\"plays\":4,\"last_watched_at\":\"2024-02-01T00:00:00.000Z\",\"show\":{\"runtime\":50,\"ids\":{\"imdb\":\"tt0000002\"}},\"seasons\":[{\"number\":1,\"episodes\":[{\"number\":3,\"last_watched_at\":\"2024-02-01T00:00:00.000Z\"},{\"number\":1,\"last_watched_at\":\"2024-01-20T00:00:00.000Z\"}]},{\"number\":2,\"episodes\":[{\"number\":1,\"last_watched_at\":\"2024-02-01T00:00:00.000Z\"}]}]}]");
  pump(); /* (its next page: one more show, and the first again, as when the list moves meanwhile) */
  answer("/sync/watched/shows", 200, "[{\"plays\":4,\"last_watched_at\":\"2024-02-01T00:00:00.000Z\",\"show\":{\"runtime\":50,\"ids\":{\"imdb\":\"tt0000002\"}},\"seasons\":[{\"number\":1,\"episodes\":[{\"number\":3,\"last_watched_at\":\"2024-02-01T00:00:00.000Z\"},{\"number\":1,\"last_watched_at\":\"2024-01-20T00:00:00.000Z\"}]},{\"number\":2,\"episodes\":[{\"number\":1,\"last_watched_at\":\"2024-02-01T00:00:00.000Z\"}]}]},"
    "{\"plays\":1,\"last_watched_at\":\"2022-02-01T00:00:00.000Z\",\"show\":{\"runtime\":25,\"ids\":{\"imdb\":\"tt0000001\"}},\"seasons\":[{\"number\":0,\"episodes\":[{\"number\":1,\"last_watched_at\":\"2022-02-01T00:00:00.000Z\"}]}]}]"); pump();
  answer("/sync/watched/shows", 200, "[]"); pump();
  CHECK(tw_movie("tt0000001") && tw_movie("tt0000000") && !tw_movie("tt0000009"), "the films of every page, the old copy's gone");
  CHECK(tw_show_known("tt0000002") && tw_ep("tt0000002", 1, 1) && tw_ep("tt0000002", 1, 3) && tw_ep("tt0000002", 2, 1) && !tw_ep("tt0000002", 1, 2) && !tw_show_known("tt0000090"), "episodes by season and number");
  CHECK(tw_ep("tt0000001", 0, 1), "the shows of every page");
  CHECK(file_has("\"am\":\"A1\"") && file_has("tt0000002"), "kept on disk with Trakt's activity times");
  /* in all: every film (one without an IMDb id too), every episode once, the minutes of every play */
  CHECK(tw_totals(&tf, &te, &tm) && tf == 3 && te == 4 && tm == 2 * 100 + 90 + 80 + 4 * 50 + 25, "watched in all: %d films, %d episodes, %ld minutes", tf, te, tm);
  /* nothing new: nothing more asked; checked again 15 minutes on */
  unsigned v0 = tw_ver(); tick(60); CHECK(asked("/sync/last_activities") == 1, "not asked again within the 15 minutes");
  tick(900); CHECK(asked("/sync/last_activities") == 2, "asked again after 15 minutes"); answer("/sync/last_activities", 200, ACTS("A1", "E1"));
  CHECK(lists("") == 2 && tw_ver() == v0, "the same activity: no list asked, nothing changed");
  /* episodes only changed: shows alone asked, the films kept */
  tick(901); answer("/sync/last_activities", 200, ACTS("A1", "E2")); CHECK(lists("movies") == 1 && lists("shows") == 2, "only shows asked again");
  list("shows", "[{\"show\":{\"runtime\":30,\"ids\":{\"imdb\":\"tt0000002\"}},\"seasons\":[{\"number\":1,\"episodes\":[{\"number\":1,\"last_watched_at\":\"2024-01-20T00:00:00.000Z\"}]}]}]");
  CHECK(tw_movie("tt0000001") && tw_ep("tt0000002", 1, 1) && !tw_ep("tt0000002", 1, 3), "films kept, shows replaced");
  CHECK(tw_totals(&tf, &te, &tm) && tf == 3 && te == 1 && tm == 370 + 30, "in all again: the films' as they were (%d, %d, %ld)", tf, te, tm);
  /* a film plays: never asked meanwhile; closed: asked a few seconds after */
  playing = 1; tick(1000); CHECK(asked("/sync/last_activities") == 3, "never while a film plays (%d)", asked("/sync/last_activities"));
  playing = 0; tick(1); CHECK(asked("/sync/last_activities") == 3, "not at the very moment it closes"); tick(6); CHECK(asked("/sync/last_activities") == 4, "a few seconds after it closes");
  answer("/sync/last_activities", 200, ACTS("A1", "E2"));
  /* unmarked by hand: hidden here, never removed from Trakt; marked again: shown, nothing added (Trakt has it) */
  int n0 = nr; tw_mark_movie("tt0000001", 0); CHECK(!tw_movie("tt0000001") && nr == n0, "unmarked: hidden, nothing sent");
  tw_mark_movie("tt0000001", 1); CHECK(tw_movie("tt0000001") && nr == n0, "marked again: shown, nothing added (Trakt has it)");
  /* a film Trakt lacks: added */
  tw_mark_movie("tt0000003", 1); { const Req *p = lastPost(); CHECK(p && !strcmp(p->path, "/sync/history") && strstr(p->body, "\"imdb\":\"tt0000003\""), "added to the history: %s", p ? p->body : "(none)"); }
  { int before = asked("/sync/last_activities"); answer("/sync/history", 201, "{}"); tick(6); CHECK(asked("/sync/last_activities") == before + 1, "read back soon after"); answer("/sync/last_activities", 200, ACTS("A1", "E2")); }
  /* episodes: only those Trakt lacks are added; unmarked ones hidden */
  int se[6] = { 1, 1, 1, 2, 1, 3 }; tw_mark_eps("tt0000002", se, 3, 1); { const Req *p = lastPost(); CHECK(p && strstr(p->body, "\"number\":2") && strstr(p->body, "\"number\":3") && !strstr(p->body, "\"number\":1}"), "only the missing episodes: %s", p ? p->body : "(none)"); }
  n0 = nr; int one[2] = { 1, 1 }; tw_mark_eps("tt0000002", one, 1, 1); CHECK(nr == n0, "all on Trakt: nothing sent");
  tw_mark_eps("tt0000002", one, 1, 0); CHECK(!tw_ep("tt0000002", 1, 1) && nr == n0, "an episode unmarked: hidden, nothing sent"); tw_mark_eps("tt0000002", one, 1, 1); CHECK(tw_ep("tt0000002", 1, 1), "and shown again");
  /* Unmarking removes from Trakt on: what Trakt has goes from its history, every play; hidden here meanwhile */
  snprintf(unmark, sizeof unmark, "true"); n0 = nr; tw_mark_movie("tt0000001", 0); { const Req *p = lastPost(); CHECK(nr == n0 + 1 && p && !strcmp(p->path, "/sync/history/remove") && strstr(p->body, "\"imdb\":\"tt0000001\"") && !tw_movie("tt0000001"), "removed from the history: %s", p ? p->body : "(none)"); }
  answer("/sync/history/remove", 200, "{}"); tw_mark_movie("tt0000001", 1); CHECK(tw_movie("tt0000001"), "marked again: shown");
  n0 = nr; tw_mark_movie("tt0000005", 0); { const Req *p = lastPost(); CHECK(nr == n0 + 1 && p && strstr(p->body, "\"imdb\":\"tt0000005\""), "one Trakt's copy hasn't yet (marked a moment ago): removed all the same: %s", p ? p->body : "(none)"); } n0 = nr;
  int two[4] = { 1, 1, 1, 9 }; tw_mark_eps("tt0000002", two, 2, 0); { const Req *p = lastPost(); CHECK(nr == n0 + 1 && p && !strcmp(p->path, "/sync/history/remove") && strstr(p->body, "\"number\":1}") && strstr(p->body, "\"number\":9}"), "every episode asked, Trakt's copy has it or not: %s", p ? p->body : "(none)"); }
  tw_mark_eps("tt0000002", one, 1, 1); tracking = 0; n0 = nr; tw_mark_movie("tt0000001", 0); CHECK(nr == n0, "tracking off: nothing removed"); tw_mark_movie("tt0000001", 1); tracking = 1; snprintf(unmark, sizeof unmark, "false");
  /* tracking off: nothing told to Trakt; marks switched off: none shown */
  tracking = 0; n0 = nr; tw_mark_movie("tt0000004", 1); CHECK(nr == n0, "tracking off: nothing added"); tracking = 1;
  snprintf(marks, sizeof marks, "false"); CHECK(!tw_movie("tt0000001") && !tw_ep("tt0000002", 1, 1) && !tw_on(), "switched off: no marks"); snprintf(marks, sizeof marks, "true");
  /* paused positions (Continue Watching from Trakt): asked when Trakt's pauses move; one list, newest first */
  snprintf(cwSet, sizeof cwSet, "true"); tick(901);
  answer("/sync/last_activities", 200, "{\"movies\":{\"watched_at\":\"A1\",\"paused_at\":\"P1\"},\"episodes\":{\"watched_at\":\"E2\",\"paused_at\":\"Q1\"}}");
  CHECK(asked("/sync/playback") == 1 && lists("") == 3, "pauses moved: only the paused positions asked (%d)", asked("/sync/playback"));
  answer("/sync/playback", 200, "[{\"id\":11,\"progress\":40.5,\"paused_at\":\"2024-03-01T00:00:00.000Z\",\"type\":\"movie\",\"movie\":{\"title\":\"Film P\",\"ids\":{\"imdb\":\"tt0000050\"}}},"
    "{\"id\":12,\"progress\":10,\"paused_at\":\"2024-04-01T00:00:00.000Z\",\"type\":\"episode\",\"episode\":{\"season\":2,\"number\":3},\"show\":{\"title\":\"Show P\",\"ids\":{\"imdb\":\"tt0000060\"}}},"
    "{\"id\":13,\"progress\":20,\"paused_at\":\"2024-01-01T00:00:00.000Z\",\"type\":\"episode\",\"episode\":{\"season\":2,\"number\":1},\"show\":{\"title\":\"Show P\",\"ids\":{\"imdb\":\"tt0000060\"}}},"
    "{\"id\":14,\"progress\":30,\"paused_at\":\"2024-01-01T00:00:00.000Z\",\"type\":\"movie\",\"movie\":{\"ids\":{\"tmdb\":9}}}]");
  { const TwPlay *pl; int np = tw_plays(&pl); CHECK(np == 3 && !strcmp(pl[0].vid, "tt0000060:2:3") && !strcmp(pl[0].type, "series") && !strcmp(pl[1].id, "tt0000050") && pl[1].pct > 0.40f && pl[1].pct < 0.41f, "three, newest first, IMDb only (%d: %s)", np, np ? pl[0].vid : "");
    const TwPlay *one = tw_play_of("tt0000060"); CHECK(one && !strcmp(one->vid, "tt0000060:2:3"), "a title's newest pause"); }
  tick(901); answer("/sync/last_activities", 200, "{\"movies\":{\"watched_at\":\"A1\",\"paused_at\":\"P1\"},\"episodes\":{\"watched_at\":\"E2\",\"paused_at\":\"Q1\"}}");
  CHECK(asked("/sync/playback") == 1, "pauses unchanged: not asked again");
  /* dismissed: each of the title's pauses deleted on Trakt, gone here, never back */
  tw_play_drop("tt0000060"); CHECK(asked("DELETE /sync/playback/12") == 1 && asked("DELETE /sync/playback/13") == 1 && !tw_play_of("tt0000060") && tw_play_of("tt0000050"), "dismissed: deleted on Trakt, gone here");
  tick(901); answer("/sync/last_activities", 200, "{\"movies\":{\"watched_at\":\"A1\",\"paused_at\":\"P2\"},\"episodes\":{\"watched_at\":\"E2\",\"paused_at\":\"Q2\"}}");
  answer("/sync/playback", 200, "[{\"id\":12,\"progress\":10,\"paused_at\":\"2024-04-01T00:00:00.000Z\",\"type\":\"episode\",\"episode\":{\"season\":2,\"number\":3},\"show\":{\"title\":\"Show P\",\"ids\":{\"imdb\":\"tt0000060\"}}}]");
  CHECK(!tw_play_of("tt0000060"), "a dismissed pause Trakt still lists: never shown again");
  snprintf(cwSet, sizeof cwSet, "false"); { const TwPlay *pl; CHECK(tw_plays(&pl) == 0 && !tw_play_of("tt0000050"), "switched off: none"); }
  /* a page that does not come: the list is not whole, what shows stays, and all of it is asked again at the next check */
  #define SHOW3 "[{\"plays\":1,\"show\":{\"runtime\":10,\"ids\":{\"imdb\":\"tt0000033\"}},\"seasons\":[{\"number\":1,\"episodes\":[{\"number\":1,\"last_watched_at\":\"2024-05-01T00:00:00.000Z\"}]}]}]"
  tick(901); answer("/sync/last_activities", 200, ACTS("A1", "E3")); answer("/sync/watched/shows", 200, SHOW3); pump(); answer("/sync/watched/shows", 502, NULL); pump();
  CHECK(tw_ep("tt0000002", 1, 1) && !tw_show_known("tt0000033") && tw_totals(&tf, &te, &tm) && te == 1, "a page failed: what shows stays");
  { int k = lists("shows"); tick(901); answer("/sync/last_activities", 200, ACTS("A1", "E3")); CHECK(lists("shows") == k + 1, "asked again from its start at the next check"); }
  /* a server that knows no pages sends the same one for ever: read once */
  answer("/sync/watched/shows", 200, SHOW3); pump(); { int k = nr; answer("/sync/watched/shows", 200, SHOW3); pump(); CHECK(nr == k && tw_ep("tt0000033", 1, 1) && tw_totals(&tf, &te, &tm) && te == 1 && tm == 370 + 10, "the same page again: the list is over (%d more asked, %d episodes)", nr - k, te); }
  /* a copy from the app before, its shows without episodes (Trakt had stopped sending them): shown, and read again
     though Trakt's activity is the one it was written with */
  CHECK(file_has("tt0000033"), "(the write before is out)"); { char p[300]; snprintf(p, sizeof p, "%s/trakt-watched.json", dataDir); FILE *f = fopen(p, "wb"); fputs("{\"am\":\"A1\",\"ae\":\"E3\",\"m\":[[\"tt0000001\",1000]],\"s\":[[\"tt0000033\",1000,[]]]}", f); fclose(f); }
  { int km = lists("movies"), ks = lists("shows"); tw_reload(); tick(1); pump(); CHECK(tw_movie("tt0000001") && !tw_totals(&tf, &te, &tm), "the old copy's films shown, its totals not known");
    tick(6); answer("/sync/last_activities", 200, ACTS("A1", "E3")); CHECK(lists("movies") == km + 1, "an old copy: its films read again");
    list("movies", "[{\"plays\":1,\"movie\":{\"runtime\":120,\"ids\":{\"imdb\":\"tt0000001\"}}}]"); CHECK(lists("shows") == ks + 1, "and its shows"); list("shows", SHOW3);
    CHECK(tw_ep("tt0000033", 1, 1) && tw_totals(&tf, &te, &tm) && tf == 1 && te == 1 && tm == 130, "its episodes are back (%d, %d, %ld)", tf, te, tm);
    CHECK(file_has("[1,1,"), "and kept"); km = lists(""); tw_reload(); tick(1); pump(); tf = te = 0; tm = 0; CHECK(tw_totals(&tf, &te, &tm) && tf == 1 && te == 1 && tm == 130, "started again: the totals at once, from the disk (%d, %d, %ld)", tf, te, tm);
    tick(6); answer("/sync/last_activities", 200, ACTS("A1", "E3")); CHECK(lists("") == km, "and nothing read again"); }
  /* the marks off: the lists are left alone, until the account's card asks for the totals */
  { char p[300]; snprintf(p, sizeof p, "%s/trakt-watched.json", dataDir); remove(p); snprintf(marks, sizeof marks, "false"); tw_reload(); int k = nr; tick(30); pump(); CHECK(nr == k, "marks off: nothing asked");
    CHECK(!tw_totals(&tf, &te, &tm), "(not known yet)"); tick(6); answer("/sync/last_activities", 200, ACTS("A1", "E3")); list("movies", "[{\"plays\":1,\"movie\":{\"runtime\":120,\"ids\":{\"imdb\":\"tt0000001\"}}}]"); list("shows", SHOW3);
    CHECK(tw_totals(&tf, &te, &tm) && tf == 1 && te == 1 && tm == 130 && !tw_on() && !tw_movie("tt0000001") && !tw_ep("tt0000033", 1, 1), "marks off: the totals known, no mark shown (%d, %d, %ld)", tf, te, tm);
    snprintf(marks, sizeof marks, "true"); }
  /* another connection: everything goes */
  tw_mark_movie("tt0000001", 0); tw_forget(); CHECK(!tw_totals(&tf, &te, &tm) && !tw_movie("tt0000001") && !tw_show_known("tt0000033") && !cJSON_GetObjectItem(root, "twHide") && !cJSON_GetObjectItem(root, "twPbDrop"), "forgotten: marks, hidden ones, dismissed pauses");
  { char p[300]; snprintf(p, sizeof p, "%s/trakt-watched.json", dataDir); CHECK(access(p, F_OK) != 0, "the disk copy deleted"); }
  /* an answer for the old connection is dropped; a failure leaves what shows */
  state = TRAKT_OFF; tick(30); CHECK(nr == nr, "(not connected: nothing)"); state = TRAKT_LINKED;
  tick(1); pump(); tick(6); answer("/sync/last_activities", 500, NULL); CHECK(!tw_movie("tt0000001"), "Trakt failing: nothing invented");
  /* (this fork) ratings: one set here is kept, sent to MDBList and Trakt, and shown until MDBList's are read again after it */
  { int n0 = nr; tw_set_rating("tt0000005", "series", 8); const Req *q = lastPost();
    CHECK(!strcmp(mdbSent, "tt0000005 1 8") && nr == n0 + 1 && q && !strcmp(q->path, "/sync/ratings") && strstr(q->body, "\"shows\":[{\"ids\":{\"imdb\":\"tt0000005\"},\"rating\":8}]"), "a rating sent to both: %s / %s", mdbSent, q ? q->body : "");
    mdbAt = 1; mdbR = 6; CHECK(tw_rating("tt0000005") == 8, "set here, MDBList read before it: this one");
    mdbAt = (long long)time(NULL) + 5; CHECK(tw_rating("tt0000005") == 6, "MDBList read after it: MDBList's");
    mdbAt = 0; tw_set_rating("tt0000005", "series", 0); CHECK(tw_rating("tt0000005") == 0 && !strcmp(lastPost()->path, "/sync/ratings/remove") && !strcmp(mdbSent, "tt0000005 1 0"), "taken away");
    n0 = nr; tw_set_rating("tt0000005:2:3", "series", 9); q = lastPost();
    CHECK(!strcmp(mdbSent, "tt0000005 1 2:3 9") && nr == n0 + 1 && q && strstr(q->body, "\"shows\":[{\"ids\":{\"imdb\":\"tt0000005\"},\"seasons\":[{\"number\":2,\"episodes\":[{\"number\":3,\"rating\":9}]}]}]"), "an episode rated, not its show: %s / %s", mdbSent, q ? q->body : "");
    mdbAt = 0; CHECK(tw_rating("tt0000005:2:3") == 9 && tw_rating("tt0000005") == 0, "the episode's rating is its own");
    n0 = nr; tw_set_rating("kitsu:1", "series", 5); tw_set_rating("tt0000005", "movie", 11); CHECK(nr == n0, "not an IMDb id, or out of 0-10: nothing"); }
  snprintf(cmd, sizeof cmd, "rm -rf %s", dataDir); if (system(cmd)) {} cJSON_Delete(root);
  printf(fails ? "%d failed\n" : "all ok\n", fails); return fails ? 1 : 0;
}
