/* what stands around the page in this test: the store in memory, the words and icons drawn written down, one pause of
   Trakt's, the clock the test moves, no network. What only draws or sounds does nothing (none.c) */
#include "core/app.h"
#include "core/json.h"
#include "core/store.h"
#include "core/stremio.h"
#include "core/taste.h"
#include "core/tmdb.h"
#include "core/traktwatch.h"
#include "core/trailer.h"
#include "screens/revpanel.h"
#include "ui/icon.h"
#include "ui/text.h"
#include "ui/widgets.h"
#include <stdio.h>
#include <string.h>

cJSON *root, *metaNow; double clk = 100; unsigned frameN = 1; int refreshed, haveTrailer, epOpen, traktDropped; TwPlay pause1; int npause;
char icons[24][24]; int nicons; char words[64][160]; int nwords;

cJSON *store_node(const char *k) { return cJSON_GetObjectItemCaseSensitive(root, k); }
void store_set_node(const char *k, cJSON *n) { if (store_node(k) == n) return; cJSON_DeleteItemFromObjectCaseSensitive(root, k); cJSON_AddItemToObject(root, k, n); }
cJSON *store_root_node(const char *k) { return store_node(k); }
void store_root_set_node(const char *k, cJSON *n) { store_set_node(k, n); }
const char *store_get(const char *k, const char *def) { return !strcmp(k, "autoBest") ? "true" : def; }
const char *store_root_get(const char *k, const char *def) { (void)k; return def; }
int best_on(void) { return 1; }

double app_now(void) { return clk; } float app_dt(void) { return 1 / 60.0f; } unsigned app_frame(void) { return frameN; } unsigned SDL_GetTicks(void) { return (unsigned)(clk * 1000); }
void app_refresh_boards(void) { refreshed++; }
const char *bg_current(void) { return ""; }
int tmdb_wait(TmdbWait *w, const char *type, const char *id, int light, float maxSec) { (void)w; (void)type; (void)id; (void)light; (void)maxSec; return 1; } /* (no translation to wait for) */
Scr SCR; TopNav topNav; uint32_t ACC, ACC2, ACC3, ACC_FG;
float nudge_x(const Nudge *n) { (void)n; return 0; } float nudge_y(const Nudge *n) { (void)n; return 0; } float app_hold_progress(void) { return 0; }

const char *T(const char *s) { return s; }
const char *T1(const char *s, const char *a, const char *b) { (void)a; (void)b; return s; }
const char *T2(const char *s, const char *a, const char *b, const char *c, const char *d) { (void)a; (void)b; (void)c; (void)d; return s; }
float text_width(const char *s, int px, int w, float t) { (void)w; (void)t; return strlen(s) * px * 0.5f; }
int text_line_height(int px) { return px * 6 / 5; }
int text_wrap_count(const char *s, float w, int max, int px, int wt, float t) { (void)s; (void)w; (void)max; (void)px; (void)wt; (void)t; return 1; }
float text_draw(const char *s, float x, float y, int px, int w, uint32_t c, float t, float mw, int al) { (void)x; (void)y; (void)px; (void)w; (void)c; (void)t; (void)mw; (void)al; if (nwords < 64) snprintf(words[nwords++], sizeof words[0], "%s", s); return 0; }
void icon_draw(const char *n, float x, float y, float size, uint32_t c) { (void)x; (void)y; (void)c; if (size == 34 && nicons < 24) snprintf(icons[nicons++], sizeof icons[0], "%s", n); } /* (34: the page's buttons) */
float key_hint(float x, float y, int k, const char *l, uint32_t c, int r) { (void)x; (void)y; (void)k; (void)l; (void)c; (void)r; return 0; }
float meta_draw_p(const MetaParts *p, float x, float y, uint32_t c, int al) { (void)p; (void)x; (void)y; (void)c; (void)al; return 0; }
float lift_begin(unsigned long long k, int f, float h, float x, float y, float w, float hh, float r) { (void)k; (void)f; (void)h; (void)x; (void)y; (void)w; (void)hh; (void)r; return 1; }
float lift_begin_z(unsigned long long k, int f, float h, float x, float y, float w, float hh, float r, float z) { (void)k; (void)f; (void)h; (void)x; (void)y; (void)w; (void)hh; (void)r; (void)z; return 1; }
float gfx_tex_fade(GLuint t) { (void)t; return 1; }

float revpanel_page_k(void) { return 0; }
int revpanel_page_episode(Item *ep) { if (epOpen && ep) { memset(ep, 0, sizeof *ep); snprintf(ep->id, sizeof ep->id, "tt0000003"); snprintf(ep->type, sizeof ep->type, "series"); snprintf(ep->videoId, sizeof ep->videoId, "tt0000003:1:1"); ep->ep = 1; } return epOpen; }
int trailer_available(const cJSON *m, const char *id) { (void)m; (void)id; return haveTrailer; }
cJSON *sb_meta_cached(const char *type, const char *id) { (void)type; return metaNow && !strcmp(js_str(metaNow, "id", ""), id) ? metaNow : NULL; }
int tw_plays(const TwPlay **out) { *out = npause ? &pause1 : NULL; return npause; }
const TwPlay *tw_play_of(const char *id) { return npause && !strcmp(pause1.id, id) ? &pause1 : NULL; }
static unsigned twVer = 1; unsigned tw_ver(void) { return twVer; }
void tw_play_drop(const char *id) { if (tw_play_of(id)) { npause = 0; traktDropped++; twVer++; } } /* (as the real one: its version moves) */
const char *taste_mark_icon(int m) { (void)m; return "mark"; }
const char *taste_mark_name(int m) { (void)m; return "Mark"; }
