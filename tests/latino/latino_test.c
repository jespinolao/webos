/* Latin American Spanish (audio setting "spl") in the best-stream score: a release that says Latino first, then one that
   says Castellano, then English; "spa" and English settings as before. Build and run: tests/latino/run.sh */
#include "core/best.h"
#include <stdio.h>
#include <string.h>

static char tbuf[4][256]; static int tn;
const char *T(const char *en) { return en; }
const char *T1(const char *en, const char *k, const char *v) {
  char *o = tbuf[tn++ & 3], key[40]; snprintf(key, sizeof key, "{%s}", k); const char *p = strstr(en, key);
  if (!p) snprintf(o, 256, "%s", en); else snprintf(o, 256, "%.*s%s%s", (int)(p - en), en, v, p + strlen(key)); return o; }
const TvCaps *best_caps(void) { return NULL; }
double best_net_mbps(void) { return 0; }

static double score(const char *fn) {
  Stream s; memset(&s, 0, sizeof s); snprintf(s.url, sizeof s.url, "https://x/%s", fn); snprintf(s.addon, sizeof s.addon, "AIOStreams");
  snprintf(s.name, sizeof s.name, "TB 1080p"); snprintf(s.title, sizeof s.title, "%s", fn); snprintf(s.filename, sizeof s.filename, "%s", fn);
  TvCaps c = { 2160, 1, 1, 0, 0, 0 }; BestRate r; return best_rate(&s, &c, 100, 45, &r) ? r.sc : -1e9; }

static int fails;
static void expect(int ok, const char *what) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) fails++; }

int main(void) {
  const char *LAT = "Show.S01E01.1080p.WEB-DL.Dual-Lat.mkv", *LAT2 = "Movie.2025.1080p.WEB-DL.LATINO.DDP5.1.mkv",
             *CAST = "Show.S01E01.1080p.WEB-DL.Castellano.mkv", *ENG = "Show.S01E01.1080p.WEB-DL.English.mkv",
             *SPA = "Show.S01E01.1080p.WEB-DL.Spanish.mkv";
  best_set_langs("spl", "");
  double lat = score(LAT), lat2 = score(LAT2), cast = score(CAST), eng = score(ENG), spa = score(SPA);
  expect(lat > cast && lat2 > cast, "spl: Latino over Castellano");
  expect(spa > cast && lat > spa, "spl: plain Spanish between Latino and Castellano");
  expect(cast > eng, "spl: Castellano still over English");
  best_set_langs("spa", "");
  expect(score(LAT) > score(ENG) && score(CAST) > score(ENG), "spa: any Spanish over English (Dual-Lat read as Spanish)");
  expect(score(LAT) == score(CAST), "spa: Latino and Castellano alike, as before");
  best_set_langs("eng", "");
  expect(score(ENG) > score(CAST) && score(ENG) > score(LAT), "eng: English first");
  return fails ? 1 : 0;
}
