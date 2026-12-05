/* The Calendar tab's dates: the episodes of the Library's series (and of series watched before, saved or not), the
   release dates of the Library's films not watched yet, and the next film of a collection whose films were watched.
   Episodes: the addons whose catalogs take calendarVideosIds (Cinemeta's calendar-videos, as the official apps ask),
   every 6 hours while the tab is used. Films: Cinemeta's release date, kept on this device (a date long past is asked
   once). A collection's next film: TMDB's release date. Main thread only, never blocks: cal_tick moves it on. */
#ifndef SB_CALENDAR_H
#define SB_CALENDAR_H
#include "core/stremio.h"

enum { CAL_EP = 0, CAL_FILM = 1, CAL_NEXT = 2 };
typedef struct { char id[SB_ID], type[16], name[160], poster[400], videoId[SB_VID], sub[200]; int kind, s, e, ymd; } CalEnt; /* ymd: 20261204 (the day it comes out) */

void cal_start(void);                  /* the tab opened: ask what is due */
void cal_tick(void);                   /* every frame while it shows */
int  cal_entries(const CalEnt **out);  /* all of them, by day */
int  cal_busy(void);                   /* still asking the addons for episodes */
unsigned cal_version(void);            /* bumps whenever the list changes */
#endif
