/* A whole episode with the timing looked after, over the real matching (src/core/subsync.c): a Spanish subtitle made for
   another cut of it, against the file's own English lines, which are only known a minute ahead. How many lines are seen
   where they are spoken is what counts. */
#include "core/autosync.h"
#include "core/subsync.h"
#include "core/addons.h"
#include "core/net.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* what subsync.c asks of the app only when another subtitle is the reference: never here */
void addon_extra_add(char *b, size_t cap, const char *k, const char *v) { (void)b; (void)cap; (void)k; (void)v; }
void addon_url(char *out, size_t cap, const char *base, const char *res, const char *type, const char *id, const char *extra) { (void)base; (void)res; (void)type; (void)id; (void)extra; if (cap) out[0] = 0; }
void subs_entry_facts(SubEntry *e, const struct cJSON *s) { (void)e; (void)s; }
const char *subs_lang_canon(const char *c, char *o, size_t cap) { snprintf(o, cap, "%s", c); return o; }
int subs_os_hash(const char *u, double *s, char *h) { (void)u; (void)s; (void)h; return 0; }
int subs_parse_body(const unsigned char *b, size_t n, Cue **o) { (void)b; (void)n; *o = NULL; return 0; }
int net_stream_sync(const char *url, int ms, NetSink sink, void *ud) { (void)url; (void)ms; (void)sink; (void)ud; return 0; }
void subs_free(Cue *c, int n) { (void)c; (void)n; }
void plat_thread_background(int n) { (void)n; }

static unsigned rs = 1; static double rnd(void) { rs = rs * 1103515245u + 12345u; return ((rs >> 16) & 0x7fff) / 32768.0; }
#define MAXL 900
static double RS_[MAXL], RE_[MAXL]; static char RT[MAXL][48]; static int nR;
static Cue X[MAXL]; static char XT[MAXL][48]; static double XTrue[MAXL]; static int nX;
static void word(char *b, size_t cap, const char *lang) { size_t o = 0; int n = 2 + (int)(rnd() * 5); for (int i = 0; i < n; i++) o += (size_t)snprintf(b + o, o < cap ? cap - o : 0, "%s%s%d", i ? " " : "", lang, (int)(rnd() * 900)); }
/* dialogue in scenes: lines close together, a pause between scenes; dense: how much is spoken */
static void episode(double len, double dense) { nR = 0; double t = 14;
  while (t < len - 40 && nR < MAXL - 1) { int n = 4 + (int)(rnd() * 14); for (int i = 0; i < n && t < len - 40 && nR < MAXL - 1; i++) { double d = 0.9 + rnd() * 2.6; RS_[nR] = t; RE_[nR] = t + d; word(RT[nR], sizeof RT[nR], "en"); nR++; t += d + 0.05 + rnd() * rnd() * 3.5; } t += (3 + rnd() * 16) / dense; } }
/* the same spoken lines as another team timed them: some joined, some left out, each a little off; off(t): what their cut lacks before t */
static void subtitle(double (*off)(double)) { nX = 0;
  for (int i = 0; i < nR; i++) { if (rnd() < .08) continue; double s = RS_[i], e = RE_[i]; if (i + 1 < nR && RS_[i + 1] - e < .35 && rnd() < .35) e = RE_[++i];
    XTrue[nX] = s; double o = off(s); X[nX].s = s - o + (rnd() - .5) * .3; X[nX].e = e - o + (rnd() - .5) * .5; word(XT[nX], sizeof XT[nX], "es"); X[nX].t = XT[nX]; nX++; } }
static double none(double t) { (void)t; return 0; }
static double cuts(double t) { return t < 200 ? 1.7 : t < 480 ? 4.7 : t < 900 ? 7.2 : 6.5; }  /* the episode of that night */
static double early(double t) { return t < 600 ? 0 : 2.4; }                                     /* right at first, a scene cut half way */
static double fps25(double t) { return t * (1 - 23.976 / 25); }                                  /* a PAL subtitle: faster all along */

static int failed;
/* watched from the start; what share of the lines came up within half a second of being spoken, and how many corrections it took */
static double watch(double len, double known, int look, int *fixes) {
  AutoSync s; autosync_reset(&s); double next = 25; int good = 0, k = 0; *fixes = 0;
  for (double t = 0; t < len; t += .5) {
    if (look && t >= next) { static SyncLine R[MAXL]; int n = 0; for (int i = 0; i < nR; i++) if (RE_[i] > t - AS_BEHIND_S && RS_[i] < t + known && RS_[i] < t + AS_AHEAD_S) { R[n].s = RS_[i]; R[n].e = RE_[i]; R[n].t = RT[i]; n++; }
      if (n < AS_LINES_MIN) next = t + autosync_wait(&s, AS_NOREF);
      else { SubSync *j = subsync_start_span(X, nX, R, n, t, AS_BEHIND_S, AS_AHEAD_S); SyncResult r; while (!subsync_poll(j, &r)) usleep(500); subsync_drop(j);
        if (r.st != SYNC_OK) next = t + autosync_wait(&s, AS_UNSURE);
        else { AsAns a = { r.d, r.f, r.score, r.margin, r.byWords }; double ch; if (autosync_judge(&s, &a, t, &ch)) { autosync_applied(&s, r.d, r.f); (*fixes)++; next = t + autosync_wait(&s, AS_FIXED); if (getenv("SB_SEE")) printf("      %4.0f s: %+.2f s (score %.2f, margin %.2f)\n", t, ch, r.score, r.margin); }
          else next = t + autosync_wait(&s, fabs(ch) < .35 ? AS_FINE : AS_UNSURE); } } }
    for (; k < nX && X[k].s * s.f + s.d <= t + .25; k++) { double shown = X[k].s * s.f + s.d; if (shown < t - .25) shown = t; if (fabs(shown - XTrue[k]) <= .5) good++; } } /* (a line the shift jumped over comes up late) */
  return nX ? 100.0 * good / nX : 0; }
static void one(const char *what, double (*off)(double), double dense, unsigned seed, double atLeast, int maxFixes) {
  rs = seed; episode(1380, dense); subtitle(off); int f0, f1; double a = watch(1380, 60, 0, &f0), b = watch(1380, 60, 1, &f1); int ok = b >= atLeast && f1 <= maxFixes; if (!ok) failed++;
  printf("%s %s: %.0f %% of the lines in place by themselves, %.0f %% looked after, %d correction(s)\n", ok ? "ok  " : "FAIL", what, a, b, f1); }
int main(void) {
  if (!getenv("SB_SYNCLOG")) freopen("/dev/null", "w", stderr);
  one("the episode of that night, cut in four places", cuts, 1, 11, 85, 12);
  one("the same, another dialogue", cuts, 1, 12, 85, 12);
  one("the same, little is spoken", cuts, .45, 13, 70, 12);
  one("right until a cut scene half way", early, 1, 21, 90, 6);
  one("a PAL subtitle", fps25, 1, 31, 85, 20);
  one("already right: never touched", none, 1, 41, 97, 0);
  one("already right, little spoken: never touched", none, .45, 42, 97, 0);
  one("already right, another dialogue: never touched", none, 1, 43, 97, 0);
  printf("%d failed\n", failed); return failed != 0; }
