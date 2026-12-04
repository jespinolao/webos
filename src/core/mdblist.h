/* MDBList (mdblist.com): what is watched here goes to the account's watched history, as Trakt is told. Playback
   through its scrobble API (start, pause, stop: a stop at 80 % or more marks it watched there), marks by hand through
   its sync API (added, or taken off). On once the person's own API key is added from the phone (Settings > Keys),
   kept in the data dir as mdblist.key (an extra profile's: its own file); with none nothing is sent. Independent of
   Trakt: either, both or neither. Main thread, never blocks. */
#ifndef SB_MDBLIST_H
#define SB_MDBLIST_H
struct cJSON;
int  mdblist_on(void);                 /* the person in use has a key */
unsigned mdblist_generation(void);     /* bumps when the key comes or goes */
void mdblist_key_clear(void);          /* "Remove the MDBList key" */
void mdblist_tick(void);               /* the queue: one call out at a time */
/* playback: kind "start", "pause" or "stop"; body: Trakt's scrobble object (movie, or show and episode, with progress),
   copied */
void mdblist_scrobble(const char *kind, const struct cJSON *body);
/* a mark by hand: a film (se NULL), or a show's episodes as season, number pairs; on: added to the watched history,
   off: taken off it */
void mdblist_mark(const char *id, const int *se, int n, int on);
#endif
