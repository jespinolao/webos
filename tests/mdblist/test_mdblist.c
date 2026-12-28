/* tests/mdblist: MDBList (src/core/mdblist.c) against a stand-in MDBList and store: the key from its file and from
   the phone, a person's own, playback in MDBList's shape, marks by hand added and taken off. tests/mdblist/run.sh */
#include "core/mdblist.h"
#include "core/net.h"
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>
#include <sys/stat.h>

/* ---- stand-ins ---- */
static char dataDir[200], person[16] = ""; static int (*phoneFn)(const char *); static int userStatus = 200;
const char *store_data_dir(void) { return dataDir; }
void profiles_person_file(const char *base, char *out, size_t cap) { if (!person[0]) snprintf(out, cap, "%s", base); else snprintf(out, cap, "mdblist-%s.key", person); }
void httpd_set_mdblist_handler(int (*fn)(const char *key)) { phoneFn = fn; }
static const char *webActs, *webSeen; /* what MDBList answers to the read back: its last activities, what was watched */
unsigned char *net_fetch_sync_hdr(const char *url, const char *h, size_t *len, int *status, int ms) { (void)h; (void)ms; *len = 0; *status = strstr(url, "/user?apikey=") ? userStatus : 404;
  const char *a = strstr(url, "/sync/last_activities?") ? webActs : strstr(url, "/sync/watched?") ? webSeen : NULL; if (!a) return NULL; *status = 200; *len = strlen(a); return (unsigned char *)strdup(a); }
typedef struct { char url[300], body[2000]; NetCb cb; void *ud; } Req; static Req R[64]; static int nr;
unsigned net_post_hdr_t(const char *url, const char *body, const char *ct, const char *h, int ms, NetCb cb, void *ud) { Req *r = &R[nr++]; snprintf(r->url, sizeof r->url, "%s", url); snprintf(r->body, sizeof r->body, "%s", body); r->cb = cb; r->ud = ud; return 1; }
/* the read back's: a thread, its answer handed back on the next frame (read_back) */
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static NetCb backCb; static void *backUd; static double clk;
unsigned net_file(const char *p, NetCb cb, void *ud) { (void)p; pthread_mutex_lock(&mu); backCb = cb; backUd = ud; pthread_mutex_unlock(&mu); return 1; }
int player_open(void) { return 0; } double app_now(void) { return clk; } void plat_thread_background(int n) {}
static void handed_back(void) { for (int w = 0; w < 400; w++) { pthread_mutex_lock(&mu); NetCb c = backCb; void *u = backUd; backCb = NULL; pthread_mutex_unlock(&mu); if (c) { c(200, NULL, 0, u); return; } usleep(5000); } }
static cJSON *nodes; cJSON *store_node(const char *k) { return cJSON_GetObjectItemCaseSensitive(nodes, k); } void store_set_node(const char *k, cJSON *n) { if (!nodes) nodes = cJSON_CreateObject(); cJSON_DeleteItemFromObjectCaseSensitive(nodes, k); cJSON_AddItemToObject(nodes, k, n); }
const char *T(const char *x) { return x; } unsigned net_get(const char *u, NetCb cb, void *ud) { return 0; } /* (Home's rows: not driven here) */
static void answer(int st) { Req *r = &R[nr - 1]; if (r->cb) { NetCb c = r->cb; r->cb = NULL; c(st, NULL, 0, r->ud); } }
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static void put(const char *name, const char *text) { char p[300]; snprintf(p, sizeof p, "%s/%s", dataDir, name); FILE *f = fopen(p, "wb"); fputs(text, f); fclose(f); }
static int has(const char *name) { char p[300]; snprintf(p, sizeof p, "%s/%s", dataDir, name); return access(p, F_OK) == 0; }
#define KEY "abcdefghij0123456789abcde"

int main(void) {
  snprintf(dataDir, sizeof dataDir, "/tmp/sbmdb.%d", (int)getpid()); char cmd[300]; snprintf(cmd, sizeof cmd, "mkdir -p %s", dataDir); if (system(cmd)) return 1;
  /* no key: off, nothing sent */
  CHECK(!mdblist_on() && phoneFn, "no key: off, the phone page's Save taken");
  cJSON *mv = cJSON_Parse("{\"movie\":{\"title\":\"x\",\"ids\":{\"imdb\":\"tt0000001\"}},\"progress\":12.5}");
  mdblist_scrobble("start", mv); mdblist_tick(); mdblist_mark("tt0000001", NULL, 0, 1); CHECK(nr == 0, "no key: nothing sent");
  /* from the phone: tried on MDBList first, then kept in the file */
  unsigned g = mdblist_generation(); userStatus = 403; CHECK(!phoneFn(" " KEY " ") && !mdblist_on() && !has("mdblist.key"), "a key MDBList refuses: not kept");
  CHECK(!phoneFn("short") && !phoneFn("abc-defghij0123456789"), "not a key: refused before MDBList is asked");
  userStatus = 200; CHECK(phoneFn(" " KEY "\n") && has("mdblist.key"), "a key MDBList takes: kept");
  { char kp[300]; struct stat st; snprintf(kp, sizeof kp, "%s/mdblist.key", dataDir); CHECK(!stat(kp, &st) && (st.st_mode & 077) == 0, "the key file: the app's alone (%o)", (unsigned)(st.st_mode & 0777)); }
  CHECK(mdblist_on() && mdblist_generation() != g, "on once the TV looks, the generation moved");
  /* playback: the queue, one call at a time, in MDBList's shape */
  mdblist_scrobble("start", mv); mdblist_tick();
  CHECK(nr == 1 && strstr(R[0].url, "https://api.mdblist.com/scrobble/start?apikey=" KEY) && strstr(R[0].body, "\"imdb\":\"tt0000001\"") && strstr(R[0].body, "\"progress\":12.5") && strstr(R[0].body, "\"app_name\":\"Stremio Origin\""), "start sent: %s %s", R[0].url, R[0].body);
  cJSON *ep = cJSON_Parse("{\"show\":{\"ids\":{\"imdb\":\"tt0000002\"}},\"episode\":{\"season\":2,\"number\":5},\"progress\":90}");
  mdblist_scrobble("stop", ep); mdblist_tick(); CHECK(nr == 1, "one call out at a time");
  answer(200); mdblist_tick(); CHECK(nr == 2 && strstr(R[1].url, "/scrobble/stop?") && strstr(R[1].body, "\"show\":{\"ids\":{\"imdb\":\"tt0000002\"},\"season\":2,\"episode\":5}") && !strstr(R[1].body, "\"episode\":{"), "an episode: season and number inside show: %s", R[1].body);
  answer(500); mdblist_tick(); CHECK(nr == 2, "failed: not again at once"); answer(200);
  /* marks by hand: a film, a show's episodes by season; on adds, off takes off */
  mdblist_mark("tt0000001", NULL, 0, 1); CHECK(strstr(R[nr - 1].url, "/sync/watched?apikey=" KEY) && !strcmp(R[nr - 1].body, "{\"movies\":[{\"ids\":{\"imdb\":\"tt0000001\"}}]}"), "a film marked: %s", R[nr - 1].body);
  int se[6] = { 1, 1, 1, 2, 2, 1 }; mdblist_mark("tt0000002", se, 3, 0);
  CHECK(strstr(R[nr - 1].url, "/sync/watched/remove?apikey=") && !strcmp(R[nr - 1].body, "{\"shows\":[{\"ids\":{\"imdb\":\"tt0000002\"},\"seasons\":[{\"number\":1,\"episodes\":[{\"number\":1},{\"number\":2}]},{\"number\":2,\"episodes\":[{\"number\":1}]}]}]}"), "episodes unmarked: %s", R[nr - 1].body);
  int n0 = nr; mdblist_mark("tmdb:123", NULL, 0, 1); CHECK(nr == n0 + 1 && strstr(R[nr - 1].body, "\"tmdb\":123"), "a TMDB id: %s", R[nr - 1].body);
  n0 = nr; mdblist_mark("kitsu:1", NULL, 0, 1); mdblist_mark("tt0000002", se, 0, 1); CHECK(nr == n0, "an id MDBList can't tell, or no episodes: nothing sent");
  /* ratings (this fork): a mark as a rating, taken away when the mark goes */
  n0 = nr; mdblist_rate("tt0000002", 1, -1, 0, 10); CHECK(nr == n0 + 1 && strstr(R[nr - 1].url, "/sync/ratings?apikey=" KEY) && !strcmp(R[nr - 1].body, "{\"shows\":[{\"ids\":{\"imdb\":\"tt0000002\"},\"rating\":10}]}"), "a show rated: %s", R[nr - 1].body);
  mdblist_rate("tt0000003", 1, 1, 5, 8); CHECK(!strcmp(R[nr - 1].body, "{\"shows\":[{\"ids\":{\"imdb\":\"tt0000003\"},\"seasons\":[{\"number\":1,\"episodes\":[{\"number\":5,\"rating\":8}]}]}]}"), "an episode rated: %s", R[nr - 1].body); n0 = nr - 1;
  mdblist_rate("tt0000001", 0, -1, 0, 0); CHECK(nr == n0 + 2 && strstr(R[nr - 1].url, "/sync/ratings/remove?apikey=") && !strcmp(R[nr - 1].body, "{\"movies\":[{\"ids\":{\"imdb\":\"tt0000001\"}}]}"), "a rating taken away: %s", R[nr - 1].body);
  n0 = nr; mdblist_rate("kitsu:1", 0, -1, 0, 7); CHECK(nr == n0, "not an IMDb id: nothing sent");
  /* read back: with the first episode watched of a season MDBList makes the season an entry of its own, dated then. It
     says that something of it was watched, never all of it (one episode of a new season marked the whole season) */
  webActs = "{\"watched_at\":\"2026-12-26T15:28:00Z\",\"episode_watched_at\":\"2026-12-26T15:28:00Z\",\"season_watched_at\":\"2026-12-26T15:28:00Z\"}";
  webSeen = "{\"movies\":[],\"shows\":[],\"seasons\":[{\"last_watched_at\":\"2026-12-26T15:28:00Z\",\"season\":{\"number\":1,\"show\":{\"ids\":{\"imdb\":\"tt0000005\"}}}},"
    "{\"last_watched_at\":\"2026-12-26T16:00:00Z\",\"season\":{\"number\":3,\"show\":{\"ids\":{\"imdb\":\"tt0000005\"}}}}],\"episodes\":[{\"last_watched_at\":\"2026-12-26T15:28:00Z\",\"episode\":{\"season\":1,\"number\":1,\"show\":{\"ids\":{\"imdb\":\"tt0000005\"}}}}],\"pagination\":{\"has_more\":false}}";
  mdblist_tick(); handed_back(); clk += 10; mdblist_tick(); handed_back();
  CHECK(mdbw_ep("tt0000005", 1, 1) > 0 && mdbw_show("tt0000005"), "the episode watched: marked, its show started");
  CHECK(mdbw_ep("tt0000005", 1, 2) < 0 && mdbw_ep("tt0000005", 1, 8) < 0, "one episode watched: the rest of its season is not");
  CHECK(mdbw_ep("tt0000005", 3, 4) > 0 && mdbw_ep("tt0000005", 2, 1) < 0, "a season there with no episode of it: marked whole; one that is not there: not");
  /* a disk copy from before has those entries too */
  put("mdblist-watched.json", "{\"w\":\"before\",\"r\":[[\"tt0000006\",1,65537,1000],[\"tt0000006\",2,1,1000]]}"); webActs = webSeen = NULL;
  snprintf(person, sizeof person, "p0"); mdblist_on(); snprintf(person, sizeof person, "%s", ""); mdblist_on(); clk += 10; mdblist_tick(); handed_back();
  CHECK(mdbw_ep("tt0000006", 1, 1) > 0 && mdbw_ep("tt0000006", 1, 2) < 0, "the disk copy: the same");
  /* another person: their own key (none here); back: the first one's again */
  snprintf(person, sizeof person, "p1"); CHECK(!mdblist_on(), "another person: no key of theirs");
  put("mdblist-p1.key", KEY "\n"); snprintf(person, sizeof person, "p2"); mdblist_on(); snprintf(person, sizeof person, "p1"); CHECK(mdblist_on(), "a person's own file: read when they are in use");
  snprintf(person, sizeof person, "%s", ""); CHECK(mdblist_on(), "main again: its key");
  /* removed: off, the file gone */
  mdblist_key_clear(); CHECK(!mdblist_on() && !has("mdblist.key"), "removed: off, the file gone");
  n0 = nr; mdblist_scrobble("start", mv); mdblist_tick(); CHECK(nr == n0, "removed: nothing sent");
  cJSON_Delete(mv); cJSON_Delete(ep);
  snprintf(cmd, sizeof cmd, "rm -rf %s", dataDir); if (system(cmd)) {}
  if (fails) { printf("%d failed\n", fails); return 1; } printf("all ok\n"); return 0;
}
