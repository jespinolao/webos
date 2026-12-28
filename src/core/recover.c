/* What the player does when a film stops for its server's sake (see recover.h) */
#include "core/recover.h"

/* another copy, for a film the TV has given up: gone to if one is ready (or before any picture, when choosing it on the
   way loses nothing), waited for while it is looked for; none at all: the same file while there are tries left */
static RcDo other(const RcSee *s, int move) {
  if (move && (s->ready || !s->ran)) return RC_MOVE;
  if (move && s->looking) return RC_HOLD;
  if (move && !s->none) return RC_LOOK;
  return s->ran && s->again < RC_AGAIN_MAX ? RC_AGAIN : RC_FAIL;
}
RcDo rc_decide(const RcSee *s) {
  int move = s->canMove && s->moved < RC_MOVE_MAX, stuck = s->trouble == 2 && !s->paused && (s->waiting || s->ahead < RC_AHEAD_S);
  if (s->away) return s->error || stuck ? RC_HOLD : RC_NOTHING;
  if (s->offline) return !s->error ? RC_NOTHING : s->ran ? RC_HOLD : RC_FAIL;
  if (!s->error) return stuck && move && (s->ready || !s->ran) ? RC_MOVE : RC_NOTHING; /* (none ready: the relay goes on asking, and the film is never closed for one that may not exist) */
  if (s->paused) return s->again < RC_AGAIN_MAX ? RC_AGAIN : RC_HOLD;
  if (s->trouble == 2) return other(s, move);
  if (!s->net) return s->relay ? RC_STRAIGHT : RC_FAIL;
  if (s->ran && s->again < RC_AGAIN_MAX) return RC_AGAIN;
  return other(s, move);
}
/* a file can say it lasts somewhat more than it does, and credits are often left out: the last minute, or the last
   twentieth of a long film, is its end */
int rc_cut_short(double at, double dur) { double tail = dur * 0.05 > 60 ? dur * 0.05 : 60; return dur > 0 && at < dur - tail; }
