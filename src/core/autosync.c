/* The subtitle's timing looked after while the film plays (see autosync.h) */
#include "core/autosync.h"
#include <math.h>

#define NOTICED 0.35 /* seconds off that one starts to notice; under it the lines stay */
#define FAR 6.0      /* a jump longer than this is asked twice, however sure the answer */

void autosync_reset(AutoSync *s) { s->d = 0; s->f = 1; s->pend = 0; s->pendN = 0; s->noRef = 0; }
void autosync_applied(AutoSync *s, double d, double f) { s->d = d; s->f = f; s->pendN = 0; }
void autosync_now(AutoSync *s, double d, double f) { s->d = d; s->f = f; }
double autosync_shift(double d, double f, double t) { return t * (f - 1) + d; }
int autosync_judge(AutoSync *s, const AsAns *a, double t, double *change) {
  double ch = autosync_shift(a->d, a->f, t) - autosync_shift(s->d, s->f, t); *change = ch;
  if (fabs(ch) < NOTICED) { s->pendN = 0; return 0; }
  if (a->byWords) return 1;
  if (a->score < 0.50f || a->margin < 0.10f) return 0;
  if (a->score >= 0.60f && a->margin >= 0.15f && fabs(ch) <= FAR) return 1;
  if (s->pendN && fabs(ch - s->pend) < 0.5) return 1; /* two answers in a row say the same */
  s->pend = ch; s->pendN = 1; return 0;
}
double autosync_wait(AutoSync *s, AsWas was) {
  if (was != AS_NOREF) { s->noRef = 0; return was == AS_FINE ? 60 : was == AS_FIXED ? 20 : 25; }
  double w = 15; for (int i = 0; i < s->noRef && w < 180; i++) w *= 2; if (s->noRef < 8) s->noRef++; /* (not read yet at first; later there is none) */
  return w > 180 ? 180 : w;
}
