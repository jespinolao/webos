/* tests/dismiss/test_dismiss.c : out of Continue Watching from the title page (its Dismiss button). The page
   (screens/detail.c), the library (core/stremio.c) and the dismissals (core/notify.c) are the real ones, driven with
   the remote's keys; the drawing only writes down what it is asked to draw, and there is no network (stubs.c) */
#include "screens/detail.h"
#include "core/app.h"
#include "core/json.h"
#include "core/keys.h"
#include "core/notify.h"
#include "core/stremio.h"
#include "core/traktwatch.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* what the stand-ins keep (stubs.c) */
extern cJSON *root; extern double clk; extern unsigned frameN; extern int refreshed, haveTrailer, epOpen, traktDropped;
extern TwPlay pause1; extern int npause; extern cJSON *metaNow;
extern char icons[24][24]; extern int nicons; extern char words[64][160]; extern int nwords;

static void frames(int n) { for (int i = 0; i < n; i++) { clk += 1 / 60.0; frameN++; detailScreen.tick(1 / 60.0f); nicons = nwords = 0; detailScreen.draw(); } }
static void press(int k) { detailScreen.key(k); frames(40); }
static int says(const char *w) { for (int i = 0; i < nwords; i++) if (!strcmp(words[i], w)) return 1; return 0; }
static const char *row(void) { static char b[400]; b[0] = 0; for (int i = 0; i < nicons; i++) { if (i) strcat(b, " "); strcat(b, icons[i]); } return b; } /* the buttons, by their icons */
static int starts(const char *w) { return !strncmp(row(), w, strlen(w)); }
static int has(const char *ic) { for (int i = 0; i < nicons; i++) if (!strcmp(icons[i], ic)) return 1; return 0; }
static void open_page(const char *id, const char *type, const char *name) {
  DetailParams p; memset(&p, 0, sizeof p); snprintf(p.it.id, sizeof p.it.id, "%s", id); snprintf(p.it.type, sizeof p.it.type, "%s", type); snprintf(p.it.name, sizeof p.it.name, "%s", name);
  cJSON_Delete(metaNow); metaNow = cJSON_CreateObject(); cJSON_AddStringToObject(metaNow, "id", id); cJSON_AddStringToObject(metaNow, "type", type); cJSON_AddStringToObject(metaNow, "name", name);
  if (!strcmp(type, "series")) { cJSON *v = cJSON_AddArrayToObject(metaNow, "videos"); for (int e = 1; e <= 2; e++) { char vid[48]; snprintf(vid, sizeof vid, "%s:1:%d", id, e); cJSON *o = cJSON_CreateObject(); cJSON_AddStringToObject(o, "id", vid); cJSON_AddNumberToObject(o, "season", 1); cJSON_AddNumberToObject(o, "episode", e); cJSON_AddStringToObject(o, "released", "2020-01-01T00:00:00.000Z"); cJSON_AddItemToArray(v, o); } }
  detailScreen.enter(&p); frames(40); }
static double place(const char *id) { return js_num(js_obj(lib_get(id), "state"), "timeOffset", -1); }
static void entry(const char *id, const char *type, const char *name, int inLib, double at) { /* a library entry; inLib 0: only watched, never added */
  char b[700]; snprintf(b, sizeof b, "{\"_id\":\"%s\",\"type\":\"%s\",\"name\":\"%s\",\"removed\":%s,\"temp\":%s,\"_mtime\":\"2026-12-01T00:00:00.000Z\",\"state\":{\"lastWatched\":\"2026-12-01T00:00:00.000Z\",\"timeOffset\":%.0f,\"duration\":6000000,\"video_id\":\"%s\"}}",
    id, type, name, inLib ? "false" : "true", inLib ? "false" : "true", at, id);
  cJSON_AddItemToObject(cJSON_GetObjectItem(root, "lib"), id, cJSON_Parse(b)); lib_invalidate(); }

int main(void) { setvbuf(stdout, NULL, _IONBF, 0);
  root = cJSON_CreateObject(); cJSON_AddObjectToObject(root, "lib"); SCR = SCR_DETAIL; Item it;
  entry("tt0000001", "movie", "Half seen", 0, 1800000); entry("tt0000002", "movie", "Not started", 1, 0); entry("tt0000003", "series", "New episode", 1, 0);
  char eps[200]; snprintf(eps, sizeof eps, "{\"eps\":{\"tt0000003\":[{\"id\":\"tt0000003:1:2\",\"r\":%.0f,\"s\":1,\"e\":2}]},\"up\":[]}", (double)time(NULL) - 86400); cJSON_AddItemToObject(root, "notifs", cJSON_Parse(eps));
  snprintf(pause1.id, sizeof pause1.id, "tt0000004"); snprintf(pause1.vid, sizeof pause1.vid, "tt0000004"); snprintf(pause1.type, sizeof pause1.type, "movie"); snprintf(pause1.title, sizeof pause1.title, "Paused on Trakt"); pause1.pct = 0.4f; pause1.at = (long long)time(NULL) - 3600; npause = 1;

  /* its Continue Watching card, found by id: whatever Home's row holds, in the Library or not */
  CHECK(lib_cw_find("tt0000001", &it) && it.cw && !strcmp(it.name, "Half seen"), "part watched, never added to the Library: found");
  CHECK(!lib_cw_find("tt0000002", &it), "nothing watched of it: not found");
  CHECK(lib_cw_find("tt0000003", &it) && it.newEp == 1, "a series there for its new episode: found");
  CHECK(lib_cw_find("tt0000004", &it) && !strcmp(it.name, "Paused on Trakt"), "Trakt's pause alone: found");
  CHECK(!lib_cw_dismiss("tt0000002"), "not in Continue Watching: nothing to dismiss");

  /* the page of a title part watched and not in the Library: Dismiss right after Play */
  open_page("tt0000001", "movie", "Half seen");
  CHECK(starts("play close "), "in progress: Play, then Dismiss (the row: %s)", row());
  CHECK(says("Resume"), "Play says Resume");
  press(K_RIGHT); CHECK(says("Dismiss"), "one press of Right: on Dismiss");
  int r0 = refreshed; press(K_OK);
  CHECK(!lib_cw_find("tt0000001", NULL), "OK: out of Continue Watching"); CHECK(place("tt0000001") == 0, "its place back to the start");
  CHECK(!lib_has("tt0000001"), "still not in the Library"); CHECK(refreshed == r0 + 1, "Home's rows told");
  CHECK(says("Dismissed") && !says("Dismiss") && starts("play check "), "the button says it is done, where it was (the row: %s)", row());
  press(K_OK); CHECK(refreshed == r0 + 1 && says("Dismissed"), "OK once more: nothing");
  press(K_LEFT); CHECK(says("Play") && !says("Resume"), "Play from the start now");
  /* played again from the page: it can be dismissed again */
  open_page("tt0000001", "movie", "Half seen"); CHECK(!has("close") && starts("play "), "opened again: no Dismiss (the row: %s)", row());
  { Item x; memset(&x, 0, sizeof x); snprintf(x.id, sizeof x.id, "tt0000001"); snprintf(x.type, sizeof x.type, "movie"); snprintf(x.name, sizeof x.name, "Half seen"); lib_get("tt0000001"); lib_set_progress("tt0000001", &x, "tt0000001", 900000, 6000000, 0); }
  cJSON *s = cJSON_GetObjectItem(lib_get("tt0000001"), "state"); cJSON_ReplaceItemInObject(s, "lastWatched", cJSON_CreateString("2026-12-02T00:00:00.000Z")); lib_invalidate();
  frames(40); CHECK(starts("play close "), "watched again: Dismiss is back (the row: %s)", row());

  /* the focus stays on its button when another comes in before it */
  open_page("tt0000002", "movie", "Not started"); CHECK(!has("close"), "nothing in progress: no Dismiss (the row: %s)", row());
  press(K_RIGHT); CHECK(says("Similar") || says("More like this"), "on Similar");
  cJSON_ReplaceItemInObject(cJSON_GetObjectItem(lib_get("tt0000002"), "state"), "timeOffset", cJSON_CreateNumber(900000)); lib_invalidate(); frames(40);
  CHECK(starts("play close "), "in progress now: Dismiss came in (the row: %s)", row()); CHECK(says("Similar") || says("More like this"), "the focus still on Similar, never on Dismiss");
  press(K_LEFT); CHECK(says("Dismiss"), "Dismiss at its left");
  haveTrailer = 1; detailScreen.enter(NULL); frames(40); haveTrailer = 0;
  CHECK(starts("play close trailer "), "with a trailer: Dismiss before it (the row: %s)", row());

  /* an episode's reviews on the page: the buttons are the episode's, Dismiss is the whole title's */
  open_page("tt0000003", "series", "New episode"); CHECK(starts("play close "), "a new episode: Dismiss too (the row: %s)", row());
  press(K_RIGHT); press(K_RIGHT); CHECK(says("Similar") || says("More like this"), "on Similar");
  epOpen = 1; frames(40); CHECK(!has("close"), "an episode open: no Dismiss (the row: %s)", row()); CHECK(says("Similar") || says("More like this"), "the focus where it was");
  epOpen = 0; frames(40); CHECK(starts("play close "), "the episode closed: Dismiss back (the row: %s)", row());
  press(K_LEFT); press(K_OK); CHECK(!lib_cw_find("tt0000003", NULL) && says("Dismissed"), "a new episode dismissed");

  /* Trakt's pause alone (another app's): dropped there too */
  open_page("tt0000004", "movie", "Paused on Trakt"); CHECK(starts("play close "), "Trakt's pause: Dismiss too (the row: %s)", row());
  press(K_RIGHT); press(K_OK); CHECK(traktDropped == 1 && !lib_cw_find("tt0000004", NULL) && says("Dismissed"), "gone here and on Trakt");

  printf(fails ? "%d FAILED\n" : "all right\n", fails); return fails != 0;
}
