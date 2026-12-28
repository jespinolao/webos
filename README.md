![Stremio Origin](docs/header-rounded.png)

<p align="center">
  <img src="docs/logo-pill.png" width="200" alt="Stremio Origin" align="middle">
  &nbsp;&nbsp;&nbsp;&nbsp;
  <img src="docs/platform-lg.svg" height="72" alt="LG" align="middle">
</p>

<h1 align="center">Stremio Origin for LG webOS</h1>

<p align="center">A native app for Stremio addons, written in C.</p>

> **This is a personal fork** of [stremio-origin/webos](https://github.com/stremio-origin/webos), on branch `origin-plus`. It is the official app plus these changes, most of them also offered upstream:
>
> | Change | Upstream PR |
> |---|---|
> | Library: a fully watched series shows under Watched (told from its cached episodes) | [#148](https://github.com/stremio-origin/webos/pull/148) |
> | Library: Watched lists every watched title, saved to the Library or not | [#149](https://github.com/stremio-origin/webos/pull/149) |
> | Dismiss rewinds the title, as the official apps do, and works in the Library | [#150](https://github.com/stremio-origin/webos/pull/150) |
> | Library: a series partly watched is In progress | [#151](https://github.com/stremio-origin/webos/pull/151) |
> | Trakt: a switch so unmarking removes from Trakt's history (off by default) | [#152](https://github.com/stremio-origin/webos/pull/152) |
> | MDBList: what you watch and mark goes to your MDBList history (key from the phone, Settings › Keys) | [#153](https://github.com/stremio-origin/webos/pull/153) |
> | Loading lines: only the ones that say what is happening (no jokes about the time, the TV or the remote). Store key `loadingJokes` = `"true"` brings them back | this fork only |
> | No About page, no support card and no update check: they belong to the official app (its donations, Discord, and updates that would replace this fork) | this fork only |
> | MDBList read back: its watched history marks cards and episodes, and its paused positions join Continue Watching (with Trakt's, or alone without Trakt). A season's own entry there means something of it was watched, never all of it | this fork only |
> | Home: two MDBList Watchlist rows (films, series) when a key is in | this fork only |
> | Title page: Watched, the marks (Love / Like / Not for me) and a Rating button apart. Rating opens ten stars (the real 1-10 scale of MDBList and Trakt): Left / Right to pick, OK sends; your MDBList ratings shown. A series is rated by its episodes (the button shows with an episode open). The marks open with OK, so they are one button on the way | this fork only |
> | Dolby Vision 8 films: a Dolby Vision try in HLS that ran ahead of real time and still showed nothing now counts as "this TV can't" (before, a heavy remux was always judged "source too slow", so every such film waited 25 s more before playing) | this fork only |
> | Embedded subtitles: a name all tracks share (a release group's tag, "BTM") gives way to the language; two alike are numbered. A track with under a quarter of the lines of another in its language (by the file's index) is taken as forced, so the full one is chosen | this fork only |
> | A seek the TV never answers (no seekDone and no sign of moving on for 20 s, not paused): the film is loaded again there instead of a spinner for good | this fork only |
> | Library counts: each show's Watched is kept as last worked out, so Watched / Not watched show at once instead of climbing each time the Library opens (a show's episode list lives in a small cache the pictures push out) | this fork only |
> | `tools/sync-upstream.sh`: brings a new official release into this branch, stopping at conflicts | this fork only |
> | Audio "Spanish (LA)": the best stream prefers a release that says Latino, then plain Spanish, then Castellano, before English (before, the setting was not known there and English came first); in a Dual file, the Latino track over the Castellano one | this fork only |
> | Calendar tab (after Library): the month as a grid with the posters of each day, and the day's list beside it. The episodes of your series (Library, and series watched before even if removed; new seasons marked), the release of saved films not watched yet, and the next film of a collection you watched (TMDB's date). CH+ / CH− change the month | this fork only |
> | A film whose server cuts it, goes silent, lets its link expire or refuses connections: the app's relay asks again from the next byte, and the TV does not notice. If the server does not come back, another copy plays from the same minute with the same subtitle. Nothing is asked while the TV goes off, the film is paused or the house has no internet, and "the end" in the middle of a film is a cut, not a film watched | this fork, with parts of [#197](https://github.com/stremio-origin/webos/pull/197) and two finds of [#170](https://github.com/stremio-origin/webos/pull/170) |
> | Downloaded subtitles kept in sync while the film plays: checked against the file's own text track about once a minute and moved when they are off (one made for another cut fits one stretch and not the next). Subtitles › Style/Delay › Keep in sync, on by default | this fork only |
> | Fewer connections to a film's server: two preview readers at most (TorBox asks for 4 connections in all, and blocks an address that opens many), and none once eight keyframes gave no picture (VC-1 films read 320 MB an episode for nothing) | this fork only |
> | Trakt: the episodes watched there mark the series again (since July 2026 Trakt sends them only when asked for, and its lists in pages: every page is read). The account's card counts its films, episodes and hours from that same history when Trakt gives none (it works them out for VIP accounts only and answers the others with zeros) | this fork only |
> | Title page: Dismiss right after Play while the title is in Continue Watching, saved to the Library or not. With Play from Home on, holding OK on a card opens this page and not the card's menu, so there was no way to take a title out from Home | this fork only |
> | From other open pull requests: shared TLS and DNS for the film's connections ([#199](https://github.com/stremio-origin/webos/pull/199), net.c), Home's row order on the other devices ([#201](https://github.com/stremio-origin/webos/pull/201)), pictures and memory ([#198](https://github.com/stremio-origin/webos/pull/198), in part), the pointer never pressing what is scrolled out of sight ([#200](https://github.com/stremio-origin/webos/pull/200), in part) | as named |
>
> No builds are published here: build it yourself with `tools/build.sh webos` and your own keys (see below and `NOTICE-keys.md`). Everything else, including the rest of this README, is upstream's.

<p align="center"><em>Stremio™ is a trademark of its owner. Stremio Origin is independent and unofficial, and is not affiliated with, endorsed by or sponsored by Stremio. LG is a trademark of its owner; its logo only shows which platform this is for.</em></p>

<p align="center">You bring your own Stremio account and your own addons. The app ships empty and plays only the stream links your addons return.</p>

## Features
- Seek previews: a picture of the film on the seek bar, for debrid and direct links
- Trakt: link with a code, scrobbling, rows on Home, watched marks and Continue Watching from Trakt
- Home, Discover, Library and Search, with the addons from your Stremio account
- Profiles: up to five people per account, with faces and an optional lock. They follow your Stremio account, and addons can be on or off per profile
- Home Studio: three Home layouts (Classic, Cinema, Unfold), Arrange rows, trailers in the poster, and Play from Home
- Player Studio: try the player's settings on a playing sample
- Taste: Love, Like or Not for me, and a For you shelf with mood pills on Discover
- Film collections in order, in the Library too, and the next film after the credits
- Live TV and sports from your addons, with All channels, Favorites, Recent and a preview as you browse
- The best stream picked in one press, and a sources tray with a tab for each addon
- Styled subtitles as the film made them, with fonts (Arabic too), size, colour, position, brightness and sync
- Forced-only subtitles; each show remembers its subtitles and audio, original language by default
- Subtitle sizes up to 300%, a format tag on every track (ASS, PGS, VobSub), and picture subtitles (PGS, VobSub, DVB) drawn by the app
- Speed from 0.5x to 2x; if a stream is refused, the next best one starts by itself
- Play a link or magnet from Search, or send one from the phone page; a Torrent server setting for a Stremio service on another computer
- Real country flags, and a short guide for people who update
- Chapters, skip intro and recap, and a next-episode card in two sizes
- Auto-play next episode, and a trailer behind Home
- Spoilers blurred for episodes you haven't watched, and upcoming episodes on Home
- A viewer notice as a film starts: an age and its reasons, from IMDb's Parents Guide
- A row for every catalog, with artwork, logos, trailers, people, reviews and ratings
- Titles and descriptions in your language
- Library, watched state and Continue Watching synced with your Stremio account
- Accent colour, a 12 or 24 hour clock and interface sounds
- Dolby Vision on TVs that support it
- DTS sound converted on the TV
- Torrents, with an optional USB drive
- Picture size: original, fill or zoom
- The app's own screen saver
- The pointer hides when idle, and OK presses what you point at
- 28 languages, Arabic included (right to left); updates and Share logs from the app

## Install
LG TVs on webOS 3 or later (ARM). With the Homebrew Channel, search for Stremio Origin. If it doesn't show up, add the repository `https://stremio-origin.github.io/webos/apps.json`. Or install the `.ipk` from [Releases](https://github.com/stremio-origin/webos/releases) with the TV in Developer Mode.

## Compatibility
Developed and tested on webOS 4.4, and reported working by users on webOS 3 to 26. [More](docs/compatibility.md).

## Privacy
- Sign-in goes directly to Stremio. Your account stays on the TV.
- A short, scrubbed device report goes out once a day, and crash reports when the app crashes, so problems can be fixed per device. One switch turns them off: Settings > About. Never titles, links or accounts. [More](https://stremioorigin.com/privacy/)
- Share logs are sent only when you press Share logs.

## Trakt
Trakt is optional. You link it with a code and the sign-in stays on the TV. While it is linked, what you watch is added to your Trakt history. The app also reads your Trakt name and stats, history, watchlist, recommendations, watched marks and paused positions, only to show them in the app. Unlink any time: Settings > Trakt > Disconnect Trakt.

Stremio Origin uses Trakt but is not endorsed or certified by Trakt.

## Support
- <img src="docs/heart.svg" height="18" align="top"> Support the project / Request a feature: [Ko-fi](https://ko-fi.com/simussu) <img src="docs/heart.svg" height="18" align="top">
- <img src="docs/discord.svg" height="18" align="top"> [Discord](https://discord.gg/SJEtyV3kW6)
- Report bugs/issues: [stremio-origin/webos/issues](https://github.com/stremio-origin/webos/issues)

## Credits
- Interface sounds: [Interface Sounds](https://kenney.nl/assets/interface-sounds) by Kenney (CC0).
- The glass look: [liquid-glass-react](https://github.com/rdev/liquid-glass-react) by rdev; the app ships a modified version.
- Torrents: [Nuvio Engine](https://github.com/NuvioMedia/nuvio-engine) (GPL-3.0); the app ships a modified version.
- Country flags: [Twemoji](https://github.com/jdecked/twemoji) by Twitter, Inc. and other contributors (CC-BY 4.0).

## Licence
GPL-3.0, see [LICENSE](LICENSE). Third-party components and their licences: [third_party/licenses/README.txt](third_party/licenses/README.txt).

Provided as is, for personal use on devices you own.
