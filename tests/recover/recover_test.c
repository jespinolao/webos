/* What the player does when a film stops: the situations are the ones the C3's log showed on 2026-12-23 and 24. */
#include "core/recover.h"
#include <stdio.h>
#include <string.h>

static int failed;
static const char *N[] = { "nothing", "hold", "again", "straight", "look", "move", "fail" };
static void is(const char *what, RcSee s, RcDo want) { RcDo got = rc_decide(&s); if (got != want) failed++; printf("%s %s%s%s\n", got == want ? "ok  " : "FAIL", what, got == want ? "" : ": ", got == want ? "" : N[got]); }
/* a film running well through the relay, half a minute of it held by the TV, other copies to go to */
static RcSee film(void) { RcSee s; memset(&s, 0, sizeof s); s.ran = s.relay = s.canMove = s.ready = 1; s.ahead = 30; return s; }

int main(void) {
  RcSee s;
  is("a film that runs is left alone", film(), RC_NOTHING);
  s = film(); s.trouble = 1; is("its server being asked again, plenty held: nothing yet", s, RC_NOTHING);
  s = film(); s.trouble = 1; s.waiting = 1; s.ahead = 0; is("its server being asked again, the picture waiting: it is given its time", s, RC_NOTHING);
  s = film(); s.trouble = 2; is("a server that does not come back, plenty held: the film plays on meanwhile", s, RC_NOTHING);
  s = film(); s.trouble = 2; s.ahead = 2; is("a server that does not come back, two seconds held: another copy before it stops", s, RC_MOVE);
  s = film(); s.trouble = 2; s.waiting = 1; s.ahead = 0.9; is("23:46:41: buffering, the node blocked: another copy, not a spinner", s, RC_MOVE);
  s = film(); s.trouble = 2; s.waiting = 1; s.canMove = s.ready = 0; is("no other copy: it goes on waiting for this one", s, RC_NOTHING);
  s = film(); s.trouble = 2; s.waiting = 1; s.ready = 0; s.looking = 1; is("another copy still being looked for: waited for, the film not closed", s, RC_NOTHING);
  s = film(); s.trouble = 2; s.waiting = 1; s.ready = 0; s.none = 1; is("looked for and there is none: this one is waited for, never closed", s, RC_NOTHING);
  s = film(); s.error = 1; s.net = 1; s.trouble = 2; s.ready = 0; s.looking = 1; is("the TV gave up while another copy is looked for: held until it is known", s, RC_HOLD);
  s = film(); s.error = 1; s.net = 1; s.trouble = 2; s.ready = 0; is("the TV gave up before any was looked for: looked for now, held meanwhile", s, RC_LOOK);
  s = film(); s.error = 1; s.net = 1; s.trouble = 2; s.ready = 0; s.none = 1; is("the TV gave up and there is no other copy: the same file tried again before giving up", s, RC_AGAIN);
  s.again = 2; is("...and said, when that fails too", s, RC_FAIL);
  s = film(); s.error = 1; s.net = 1; s.trouble = 2; is("23:47:06: the TV gave up on a blocked node: another copy", s, RC_MOVE);
  s = film(); s.error = 1; s.net = 1; s.trouble = 2; s.canMove = s.ready = 0; s.again = 2; is("the same with no other copy: said", s, RC_FAIL);
  s = film(); s.error = 1; s.net = 1; is("a passing network error in the film: the same file, the same minute", s, RC_AGAIN);
  s = film(); s.error = 1; s.net = 1; s.again = 2; is("twice again and it fails still: another copy", s, RC_MOVE);
  s = film(); s.error = 1; s.net = 1; s.again = 2; s.canMove = 0; is("twice again, no other copy: said", s, RC_FAIL);
  s = film(); s.error = 1; is("an error of another kind through the relay: the file straight, as before", s, RC_STRAIGHT);
  s = film(); s.error = 1; s.relay = 0; is("an error of another kind, the file straight already: said", s, RC_FAIL);
  s = film(); s.ran = s.ready = 0; s.error = 1; s.net = 1; s.trouble = 2; is("00:04:22: blocked at the start: the next copy by itself", s, RC_MOVE);
  s = film(); s.ran = 0; s.error = 1; is("refused at the start through the relay: the file straight, as before", s, RC_STRAIGHT);
  s = film(); s.ran = 0; s.error = 1; s.relay = 0; is("refused at the start, straight: its format, said", s, RC_FAIL);
  s = film(); s.ran = s.ready = 0; s.error = 1; s.relay = 0; s.net = 1; is("no connection at the start, straight: the next copy", s, RC_MOVE);
  s = film(); s.error = 1; s.net = 1; s.trouble = 2; s.moved = 5; s.again = 2; is("five copies tried by itself, and this one again: enough, said", s, RC_FAIL);
  s = film(); s.trouble = 2; s.waiting = 1; s.moved = 5; is("five copies tried by itself, buffering: this one is waited for", s, RC_NOTHING);
  s = film(); s.error = 1; s.away = 1; is("01:46:55: error 600 as the TV goes off: nothing asked", s, RC_HOLD);
  s = film(); s.trouble = 2; s.waiting = 1; s.away = 1; is("blocked while the app is not in front: nothing asked", s, RC_HOLD);
  s = film(); s.trouble = 2; s.ahead = 1; s.paused = 1; is("blocked while paused: nothing, it plays on nothing by itself", s, RC_NOTHING);
  s = film(); s.error = 1; s.net = 1; s.paused = 1; is("the TV drops a paused film: loaded again where it was, paused", s, RC_AGAIN);
  s = film(); s.error = 1; s.net = 1; s.paused = 1; s.again = 2; is("twice again and it fails still, paused: left until it is played", s, RC_HOLD);
  s = film(); s.error = 1; s.net = 1; s.trouble = 1; is("the TV gave up while the relay was still asking: the same file, the same minute", s, RC_AGAIN);
  s = film(); s.trouble = 2; s.waiting = 1; s.offline = 1; is("the house without internet, buffering: waited for", s, RC_NOTHING);
  s = film(); s.error = 1; s.net = 1; s.offline = 1; s.again = 2; is("the TV gave up while the house is offline: left where it is until it is back", s, RC_HOLD);
  s = film(); s.error = 1; s.net = 1; s.offline = 1; s.ran = 0; is("offline from the start: said", s, RC_FAIL);
  /* "the end", said by the TV: of the film, or of a file cut short */
  struct { const char *what; double at, dur; int cut; } E[] = { { "ten minutes into an episode of 23: cut short", 600, 1366, 1 }, { "an hour into a film of two: cut short", 3600, 7200, 1 }, { "its last second: the end", 1365.5, 1366, 0 },
    { "a file said to last half a minute more than it does: the end", 1336, 1366, 0 }, { "in the credits of a film: the end", 6900, 7200, 0 }, { "a length nobody told: the end", 600, 0, 0 }, { "a clip of 40 s left at 20: the end", 20, 40, 0 } };
  for (size_t i = 0; i < sizeof E / sizeof *E; i++) { int c = rc_cut_short(E[i].at, E[i].dur); if (c != E[i].cut) failed++; printf("%s %s\n", c == E[i].cut ? "ok  " : "FAIL", E[i].what); }
  printf("%d failed\n", failed); return failed != 0; }
