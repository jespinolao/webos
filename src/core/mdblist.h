/* MDBList (mdblist.com): what is watched here goes to the account's watched history, as Trakt is told. Playback
   through its scrobble API (start, pause, stop: a stop at 80 % or more marks it watched there), marks by hand through
   its sync API (added, or taken off). On once the person's own API key is added from the phone (Settings > Keys),
   kept in the data dir as mdblist.key (an extra profile's: its own file); with none nothing is sent. Independent of
   Trakt: either, both or neither. Main thread, never blocks. */
#ifndef SB_MDBLIST_H
#define SB_MDBLIST_H
#include <stddef.h>
#include "core/stremio.h"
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
/* Read back (this fork): what the account has watched and its paused positions, shown with Trakt's (core/traktwatch.c
   asks these): kept small, on disk between launches, asked again only when MDBList's last activities moved (at the
   start, every 15 minutes, a few seconds after a film is closed); the pages are read on a thread of their own */
struct TwPlay;
long long mdbw_movie(const char *id);                       /* when it was last watched (s), 0 not watched */
int       mdbw_show(const char *id);                        /* any of it watched */
long long mdbw_ep(const char *id, int season, int episode); /* the episode's (or its whole season's) time, -1 not watched */
int       mdbw_rating(const char *id, long long *at);       /* the account's rating of a film or show, 0 none; at: when the ratings were read (0 never) */
int       mdbw_plays(const struct TwPlay **out);            /* paused positions, newest first */
void      mdbw_play_drop(long long pid);                    /* dismissed: hidden here (MDBList can't delete one) */
int       mdbw_on(void);                                    /* a key, as last read (cheap: asked per card) */
unsigned  mdbw_ver(void);                                   /* bumps when any of the above changes */
void      mdbw_check_soon(void);                            /* back in front: asked now */
/* Home's rows (this fork): the account's MDBList Watchlist, films and series, asked as an addon's catalog
   ("mdblist:w/<type>", answered with {"metas": [...]}); none without a key */
/* a rating 1-10 for a film or a show (IMDb id), 0: taken away */
void mdblist_rate(const char *id, int series, int season, int episode, int rating); /* (an episode: season and episode > 0, id the show's) */
int  mdbrows_defs(CatalogDef *out, int max);
int  mdbrows_is(const char *url);
void mdbrows_fetch(const char *url, void (*cb)(int status, const unsigned char *body, size_t len, void *ud), void *ud);
#endif
