/* (this fork) What the player does when a film stops for its server's sake: a debrid's node that cuts a paused player,
   goes quiet in the middle of a film or takes no connection from this address for a while. The relay (core/hproxy) asks
   again by itself meanwhile; this says when that is not enough. Pure: what is seen in, what to do out. */
#ifndef SB_RECOVER_H
#define SB_RECOVER_H
typedef struct {
  int error;     /* the TV gave the stream up */
  int net;       /* ...and its codes speak of the network or of a file cut short, not of a format it refuses */
  int trouble;   /* the relay's word (hproxy_trouble): 1 the server is being asked again, 2 it does not come back */
  int waiting;   /* the picture stands still for bytes */
  double ahead;  /* seconds of film the TV still holds */
  int ran;       /* the picture had run */
  int relay;     /* the film comes through the relay */
  int away;      /* the app is not in front (another one is, or the TV is going off) */
  int offline;   /* the TV says the house has no internet: waited for, another copy would not come either */
  int paused;    /* by the viewer: never made to play again by itself */
  int again;     /* times this file was loaded again without running on in between */
  int moved;     /* copies gone to by itself lately */
  int canMove;   /* other copies can be asked for */
  int ready;     /* one is found and waiting */
  int looking;   /* one is being looked for */
  int none;      /* looked for already: there is no other */
} RcSee;
typedef enum {
  RC_NOTHING,    /* it plays, or is waited for */
  RC_HOLD,       /* nothing asked while the app is not in front, the film is paused or the house offline */
  RC_AGAIN,      /* the same file loaded again at its minute (paused, if it was) */
  RC_STRAIGHT,   /* the same file without the relay, at its minute */
  RC_LOOK,       /* another copy looked for, the film held where it is */
  RC_MOVE,       /* another copy of the title, from the same minute (at the start, before any picture: chosen on the way) */
  RC_FAIL        /* said on the screen */
} RcDo;
#define RC_AGAIN_MAX 2
#define RC_MOVE_MAX 5
#define RC_AHEAD_S 3.0 /* with less film than this held, another copy is looked for before the picture stops */
RcDo rc_decide(const RcSee *s);
int  rc_cut_short(double at, double dur); /* 1: "the end" the TV says at this moment is not the film's: its file was cut short */
#endif
