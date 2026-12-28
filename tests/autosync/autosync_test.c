/* When the subtitle's timing is corrected by itself. The first case is an episode as it was watched on 2026-12-24: a
   subtitle made for another cut, lined up by hand four times; the answers are the ones the matching gave then. */
#include "core/autosync.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static int failed;
#define CHECK(c, ...) do { int ok_ = (c); if (!ok_) failed++; printf("%s ", ok_ ? "ok  " : "FAIL"); printf(__VA_ARGS__); printf("\n"); } while (0)
static AsAns ans(double d, double f, double score, double margin) { AsAns a; memset(&a, 0, sizeof a); a.d = d; a.f = f; a.score = (float)score; a.margin = (float)margin; return a; }
/* judges, and applies what it says, as the player does */
static int turn(AutoSync *s, AsAns a, double t) { double ch = 0; autosync_now(s, s->d, s->f); /* (the player says each time what is on the lines) */ int fix = autosync_judge(s, &a, t, &ch); if (fix) autosync_applied(s, a.d, a.f); return fix; }
static double shift(const AutoSync *s, double t) { return autosync_shift(s->d, s->f, t); }

int main(void) {
  AutoSync s; double ch;
  autosync_reset(&s);
  CHECK(turn(&s, ans(1.70, 1.0, .82, .32), 96) && fabs(shift(&s, 96) - 1.70) < .01, "1:36, 1.7 s off: corrected at once");
  CHECK(turn(&s, ans(5.10, .9990, .74, .20), 361) && fabs(shift(&s, 361) - 4.74) < .02, "6:01, 3 s more: corrected");
  CHECK(turn(&s, ans(7.15, 1.0, .83, .27), 612) && fabs(shift(&s, 612) - 7.15) < .02, "10:12, 2.7 s more: corrected");
  CHECK(turn(&s, ans(5.40, 1.0010, .76, .48), 1054) && fabs(shift(&s, 1054) - 6.45) < .02, "17:34, 0.7 s back: corrected");
  CHECK(!turn(&s, ans(5.45, 1.0010, .80, .40), 1100), "the same answer again: left alone");

  autosync_reset(&s);
  CHECK(!turn(&s, ans(.2, 1.0, .9, .5), 300), "a fifth of a second is not worth moving lines");
  CHECK(!turn(&s, ans(3.0, 1.0, .48, .09), 300), "an answer that hardly beats the others: not believed");
  CHECK(!turn(&s, ans(3.0, 1.0, .48, .09), 330), "nor twice, being that weak");
  CHECK(!turn(&s, ans(2.0, 1.0, .55, .12), 360), "a middling answer: waits for another");
  CHECK(turn(&s, ans(2.1, 1.0, .56, .12), 390), "...and is believed when the next one agrees");
  autosync_reset(&s);
  CHECK(!turn(&s, ans(2.0, 1.0, .55, .12), 360) && !turn(&s, ans(-4.0, 1.0, .55, .12), 390), "two middling answers that disagree: neither");

  autosync_reset(&s);
  CHECK(!turn(&s, ans(18.0, 1.0, .80, .30), 200), "a jump of 18 s: asked twice, however sure");
  CHECK(turn(&s, ans(18.1, 1.0, .78, .28), 230), "...and made when it holds");
  autosync_reset(&s);
  { AsAns a = ans(18.0, 1.0, 1, 1); a.byWords = 1; CHECK(turn(&s, a, 200), "the same words on both sides: believed at once, however far"); }

  autosync_reset(&s);
  { AsAns a = ans(4.0, 1.0, .9, .4); ch = 0; autosync_judge(&s, &a, 100, &ch); CHECK(fabs(ch - 4.0) < .01, "it says how much the lines move where the film is"); }
  autosync_applied(&s, 1.0, 1.0); { AsAns a = ans(4.0, 1.0, .9, .4); ch = 0; autosync_judge(&s, &a, 100, &ch); CHECK(fabs(ch - 3.0) < .01, "...counted from what is applied already"); }

  /* how long until the next look */
  autosync_reset(&s);
  CHECK(autosync_wait(&s, AS_FIXED) <= 30, "after a correction: looked at again soon");
  CHECK(autosync_wait(&s, AS_FINE) >= 45 && autosync_wait(&s, AS_FINE) <= 90, "in sync: about once a minute");
  CHECK(autosync_wait(&s, AS_UNSURE) <= 30, "unsure: soon");
  for (int i = 0; i < 8; i++) (void)autosync_wait(&s, AS_NOREF);
  CHECK(autosync_wait(&s, AS_NOREF) >= 120, "nothing to compare with, time after time: seldom");
  autosync_reset(&s); CHECK(autosync_wait(&s, AS_NOREF) <= 30, "...the first time it may just not be read yet");
  printf("%d failed\n", failed); return failed != 0; }
