/* (this fork) The subtitle's timing looked after while the film plays. core/subsync says where a stretch of the film's own
   subtitle track puts the lines; a subtitle made for another cut of the title fits one stretch and not the next (one
   episode needed four corrections by hand), so it is asked again every minute or so, and this says whether its answer
   is worth moving the lines for. Pure. */
#ifndef SB_AUTOSYNC_H
#define SB_AUTOSYNC_H
#define AS_BEHIND_S 60.0  /* the stretch looked at, around the playhead: short, so a cut a minute back no longer weighs */
#define AS_AHEAD_S 120.0
#define AS_LINES_MIN 10   /* the file's own lines needed in it */
typedef struct { double d, f; float score, margin; int byWords; } AsAns; /* the answer: a line's time = its own * f + d; how well it fits, by how much it beats the next one; byWords: the same words on both sides */
typedef struct { double d, f; double pend; int pendN, noRef; } AutoSync;  /* d, f: what is applied now */
typedef enum { AS_FINE, AS_FIXED, AS_UNSURE, AS_NOREF } AsWas;
void   autosync_reset(AutoSync *s);                      /* a new subtitle, its lines at their own times */
void   autosync_applied(AutoSync *s, double d, double f); /* the lines moved (by this, or by the viewer's Sync) */
void   autosync_now(AutoSync *s, double d, double f);     /* what is on the lines at this moment, said before each judging: an answer waiting for a second one goes on waiting */
double autosync_shift(double d, double f, double t);     /* how far that puts the lines from their own times, at film time t */
int    autosync_judge(AutoSync *s, const AsAns *a, double t, double *change); /* 1: worth applying; change: how much the lines move at t */
double autosync_wait(AutoSync *s, AsWas was);            /* seconds until the next look */
#endif
