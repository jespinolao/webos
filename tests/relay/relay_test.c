/* The film's relay over the real network code, between a TV that asks once and a file server that misbehaves the way a
   debrid's node did on 2026-12-23: it cut a paused player, went quiet in the middle of an episode, then refused every new
   connection. What matters is the TV's side: one answer, every byte of it, in order. */
#include "core/hproxy.c" /* (its own reader is checked too) */
#undef T_
#undef M
#include "platform/plat.h"
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

/* ---- what the app gives these files ---- */
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
Uint32 SDL_GetTicks(void) { return (Uint32)(now_s() * 1000); }
void SDL_Delay(Uint32 ms) { usleep(ms * 1000); }
char *SDL_GetBasePath(void) { return NULL; }
void SDL_free(void *p) { free(p); }
void plat_thread_background(int n) { (void)n; }
int plat_mem_free_mb(void) { return 500; }
const char *plat_device_name(void) { return "test"; }
const char *update_current(void) { return "0"; }

/* ---- the file: any byte of it told from its place, so a byte out of order or repeated shows ---- */
static unsigned char byte_at(long long i) { unsigned x = (unsigned)(i >> 2) * 2654435761u; return (unsigned char)((x >> ((i & 3) * 8)) ^ (unsigned)(i >> 13)); }

/* ---- the servers: an address that redirects (the addon's), and the file's own, which misbehaves ---- */
static struct {
  long long len;                   /* the file's length now (another length: another file) */
  int cuts; long cutAfter;         /* the next answers that end after that many bytes */
  int hushes; long hushAfter;      /* the next answers that go quiet after that many, the connection left open */
  int minTok;                      /* an address handed out before this one: 403 */
  int noRange;                     /* Range ignored: the whole file, from its start */
  int takesMs;                     /* a player that takes nothing for that long is cut (0: never) */
  int linkMs;                      /* how long the address takes to answer (a debrid making its link) */
  int noLen, hushMs;               /* the length not told; the silence ends after that long and it goes on */
  int links, files, open, tok;     /* asked so far: the address, the file; connections open now; the last token */
} S;
static pthread_mutex_t sMu = PTHREAD_MUTEX_INITIALIZER;
static int linkPort, filePort, fileSock = -1, linkSock = -1;
static int conns[64], nConns; /* the file's open connections, to drop them all at once */
static void conn_add(int fd) { pthread_mutex_lock(&sMu); if (nConns < 64) conns[nConns++] = fd; S.open++; pthread_mutex_unlock(&sMu); }
static void conn_del(int fd) { pthread_mutex_lock(&sMu); for (int i = 0; i < nConns; i++) if (conns[i] == fd) { conns[i] = conns[--nConns]; break; } S.open--; pthread_mutex_unlock(&sMu); }
static int open_now(void) { pthread_mutex_lock(&sMu); int n = S.open; pthread_mutex_unlock(&sMu); return n; }
static int put(int fd, const void *p, size_t n) { const char *c = p; while (n) { ssize_t k = send(fd, c, n, MSG_NOSIGNAL); if (k <= 0) return 0; c += k; n -= (size_t)k; } return 1; }
static int read_req(int fd, char *b, size_t cap) { size_t g = 0; while (g + 1 < cap) { ssize_t k = recv(fd, b + g, cap - 1 - g, 0); if (k <= 0) return 0; g += (size_t)k; b[g] = 0; if (strstr(b, "\r\n\r\n")) return 1; } return 0; }
static void *serve_link(void *a) { int fd = (int)(intptr_t)a; char b[8192], h[512];
  while (read_req(fd, b, sizeof b)) { pthread_mutex_lock(&sMu); S.links++; int t = ++S.tok, ms = S.linkMs; pthread_mutex_unlock(&sMu); usleep((useconds_t)ms * 1000);
    int k = snprintf(h, sizeof h, "HTTP/1.1 302 Found\r\nLocation: http://127.0.0.1:%d/file.mkv?t=%d\r\nContent-Length: 0\r\n\r\n", filePort, t); if (!put(fd, h, (size_t)k)) break; }
  close(fd); return NULL; }
static void *serve_file(void *a) { int fd = (int)(intptr_t)a; char b[8192], h[512]; conn_add(fd);
  while (read_req(fd, b, sizeof b)) {
    pthread_mutex_lock(&sMu); S.files++; long long len = S.len; int tok = 0; { char *q = strstr(b, "t="); if (q) tok = atoi(q + 2); } int old = tok < S.minTok, noRange = S.noRange || S.noLen, takes = S.takesMs, noLen = S.noLen, hushMs = S.hushMs;
    long cut = -1, hush = -1; if (!old) { if (S.cuts > 0) { S.cuts--; cut = S.cutAfter; } else if (S.hushes > 0) { S.hushes--; hush = S.hushAfter; } } pthread_mutex_unlock(&sMu);
    if (old) { const char *n = "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\n\r\n"; if (!put(fd, n, strlen(n))) break; continue; }
    long long from = 0, to = len - 1; int part = 0; { char *r = strcasestr(b, "\r\nrange: bytes="); if (r && !noRange) { part = 1; long long x = 0, y = -1; int g = sscanf(r + 15, "%lld-%lld", &x, &y); from = x; if (g == 2 && y >= 0 && y < to) to = y; } }
    if (from >= len) { const char *n = "HTTP/1.1 416 Range Not Satisfiable\r\nContent-Length: 0\r\n\r\n"; if (!put(fd, n, strlen(n))) break; continue; }
    int k = part ? snprintf(h, sizeof h, "HTTP/1.1 206 Partial Content\r\nContent-Type: video/x-matroska\r\nContent-Range: bytes %lld-%lld/%lld\r\nContent-Length: %lld\r\n\r\n", from, to, len, to - from + 1)
                 : noLen ? snprintf(h, sizeof h, "HTTP/1.1 200 OK\r\nContent-Type: video/mp2t\r\nConnection: close\r\n\r\n")
                 : snprintf(h, sizeof h, "HTTP/1.1 200 OK\r\nContent-Type: video/x-matroska\r\nContent-Length: %lld\r\n\r\n", len);
    if (takes) { struct timeval tv = { takes / 1000, takes % 1000 * 1000 }; setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv); }
    if (!put(fd, h, (size_t)k)) break;
    unsigned char out[16384]; long sent = 0; int over = 0;
    for (long long i = from; i <= to && !over; ) { int n = to - i + 1 < (long long)sizeof out ? (int)(to - i + 1) : (int)sizeof out;
      if (cut >= 0 && sent + n > cut) n = (int)(cut - sent); if (hush >= 0 && sent + n > hush) n = (int)(hush - sent);
      for (int j = 0; j < n; j++) out[j] = byte_at(i + j);
      if (n > 0 && !put(fd, out, (size_t)n)) { over = 1; break; } i += n; sent += n;
      if (cut >= 0 && sent >= cut) over = 1;
      if (hush >= 0 && sent >= hush && hushMs) { usleep((useconds_t)hushMs * 1000); hush = -1; }
      if (hush >= 0 && sent >= hush) { char x; while (recv(fd, &x, 1, 0) > 0) {} over = 1; } } /* (quiet until the other side leaves) */
    if (over || noLen) break; }
  conn_del(fd); close(fd); return NULL; }
typedef struct { int sock; void *(*fn)(void *); } Acc;
static void *acc_loop(void *a) { Acc c = *(Acc *)a; free(a); for (;;) { int fd = accept(c.sock, NULL, NULL); if (fd < 0) return NULL; pthread_t t; if (pthread_create(&t, NULL, c.fn, (void *)(intptr_t)fd)) close(fd); else pthread_detach(t); } }
static int listen_on(int port, void *(*fn)(void *), int *sockOut) {
  int s = socket(AF_INET, SOCK_STREAM, 0), one = 1; setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); a.sin_port = htons((unsigned short)port); socklen_t al = sizeof a;
  if (bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 32) || getsockname(s, (struct sockaddr *)&a, &al)) { perror("listen"); exit(2); }
  Acc *c = malloc(sizeof *c); c->sock = s; c->fn = fn; pthread_t t; pthread_create(&t, NULL, acc_loop, c); pthread_detach(t); if (sockOut) *sockOut = s; return ntohs(a.sin_port); }
/* the node blocks this address: what is open is dropped, nothing new is taken */
static void file_down(void) { shutdown(fileSock, SHUT_RDWR); close(fileSock); fileSock = -1; pthread_mutex_lock(&sMu); for (int i = 0; i < nConns; i++) shutdown(conns[i], SHUT_RDWR); pthread_mutex_unlock(&sMu); }
static void file_up(void) { if (fileSock < 0) listen_on(filePort, serve_file, &fileSock); }
/* ...or it answers nothing at all: a full queue nobody empties drops every new connection's first packet */
static int hole[4] = { -1, -1, -1, -1 };
static void file_hole(void) { file_down(); struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); a.sin_port = htons((unsigned short)filePort); int one = 1;
  hole[0] = socket(AF_INET, SOCK_STREAM, 0); setsockopt(hole[0], SOL_SOCKET, SO_REUSEADDR, &one, sizeof one); if (bind(hole[0], (struct sockaddr *)&a, sizeof a) || listen(hole[0], 0)) { perror("hole"); exit(2); }
  for (int i = 1; i < 4; i++) { hole[i] = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0); connect(hole[i], (struct sockaddr *)&a, sizeof a); } usleep(50000); }
static void file_unhole(void) { for (int i = 3; i >= 0; i--) { close(hole[i]); hole[i] = -1; } usleep(50000); file_up(); }
static void *hole_later(void *a) { usleep((useconds_t)(intptr_t)a * 1000); file_hole(); return NULL; }
/* the house itself without internet: not the film's server alone, but the address that leads to it too */
static void house_down(void) { shutdown(linkSock, SHUT_RDWR); close(linkSock); linkSock = -1; file_down(); }
static void house_up(void) { if (linkSock < 0) listen_on(linkPort, serve_link, &linkSock); file_up(); }
static void *up_later(void *a) { usleep((useconds_t)(intptr_t)a * 1000); file_up(); return NULL; }
static void *down_later(void *a) { usleep((useconds_t)(intptr_t)a * 1000); file_down(); return NULL; }

/* ---- the TV: asks once, reads to the end, may stop taking bytes for a while (a pause) or leave ---- */
typedef struct { int status; long long len, got; int bad; double secs; } Got;
static int tv_open(const char *url, long long from, Got *g) {
  int port = 0; char path[4096] = ""; sscanf(url, "http://127.0.0.1:%d%4095s", &port, path);
  int s = socket(AF_INET, SOCK_STREAM, 0), rb = 65536; setsockopt(s, SOL_SOCKET, SO_RCVBUF, &rb, sizeof rb);
  struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); a.sin_port = htons((unsigned short)port);
  if (connect(s, (struct sockaddr *)&a, sizeof a)) { close(s); return -1; }
  struct timeval tv = { 20, 0 }; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  char q[4600]; int k = snprintf(q, sizeof q, "GET %s HTTP/1.1\r\nHost: 127.0.0.1\r\nRange: bytes=%lld-\r\n\r\n", path, from); put(s, q, (size_t)k);
  char h[4096]; size_t n = 0; while (n + 1 < sizeof h) { if (recv(s, h + n, 1, 0) != 1) break; h[++n] = 0; if (n >= 4 && !memcmp(h + n - 4, "\r\n\r\n", 4)) break; } h[n] = 0;
  sscanf(h, "HTTP/%*s %d", &g->status); char *c = strcasestr(h, "content-length:"); g->len = c ? atoll(c + 15) : -1; return s; }
static Got tv_read(const char *url, long long from, long long pauseAt, int pauseMs) {
  Got g; memset(&g, 0, sizeof g); double t0 = now_s(); int s = tv_open(url, from, &g); if (s < 0) { g.status = -1; return g; }
  static unsigned char b[65536]; ssize_t k; int paused = 0;
  while ((k = recv(s, b, sizeof b, 0)) > 0) { for (ssize_t i = 0; i < k; i++) if (b[i] != byte_at(from + g.got + i)) { if (!g.bad) g.bad = 1; }
    g.got += k; if (pauseMs && !paused && g.got >= pauseAt) { paused = 1; usleep((useconds_t)pauseMs * 1000); } }
  close(s); g.secs = now_s() - t0; return g; }

/* ---- the subtitle reader's tap: it must see the film's bytes once each, in order, and one opening per answer ---- */
static struct { int opens, closes, bad; long long at, fed; } TP;
static void *tp_open(void *ud, long long at) { (void)ud; TP.opens++; TP.at = at; return &TP; }
static void tp_feed(void *st, const unsigned char *p, long n) { (void)st; for (long i = 0; i < n; i++) if (p[i] != byte_at(TP.at + i)) TP.bad = 1; TP.at += n; TP.fed += n; }
static void tp_close(void *st) { (void)st; TP.closes++; }
static void tp_ref(void *ud, int d) { (void)ud; (void)d; }
static const HpTapOps TAP = { tp_open, tp_feed, tp_close, tp_ref };

/* ---- the checks ---- */
static int failed, nTest;
#define CHECK(c, ...) do { if (!(c)) { failed++; printf("    FAIL: "); printf(__VA_ARGS__); printf("  (%s:%d)\n", __FILE__, __LINE__); } } while (0)
static char link_[64], rel[8192];
static void fresh(long long len) { pthread_mutex_lock(&sMu); int tok = S.tok, op = S.open; memset(&S, 0, sizeof S); S.len = len; S.tok = tok; S.open = op; pthread_mutex_unlock(&sMu); memset(&TP, 0, sizeof TP); file_up();
  static int ud; hproxy_tap_url(link_, &TAP, &ud, rel, sizeof rel); }
static void whole(const char *what, Got g, long long want) {
  CHECK(g.status == 206 || g.status == 200, "%s: the TV was answered %d", what, g.status); CHECK(g.len == want, "%s: %lld bytes promised, %lld expected", what, g.len, want);
  CHECK(g.got == want, "%s: %lld of %lld bytes arrived", what, g.got, want); CHECK(!g.bad, "%s: bytes out of place", what); }
#define T_(name) static void name(void)
#define M (1 << 20)

T_(a_healthy_server_passes_the_file_through) { fresh(6 * M); whole("healthy", tv_read(rel, 0, 0, 0), 6 * M); }
T_(a_cut_in_the_middle_goes_unnoticed) { fresh(6 * M); S.cuts = 1; S.cutAfter = 2 * M + 777; Got g = tv_read(rel, 0, 0, 0); whole("one cut", g, 6 * M); CHECK(hproxy_trouble(rel) == 0, "trouble left on after it went well"); }
T_(many_cuts_go_unnoticed) { fresh(6 * M); S.cuts = 5; S.cutAfter = M - 3; whole("five cuts", tv_read(rel, 0, 0, 0), 6 * M); }
T_(a_cut_after_a_seek_goes_on_from_the_right_byte) { fresh(6 * M); S.cuts = 1; S.cutAfter = M + 1; whole("a seek, a cut", tv_read(rel, 3 * M + 5, 0, 0), 3 * M - 5); }
T_(a_server_gone_quiet_is_asked_again) { fresh(6 * M); S.hushes = 1; S.hushAfter = 2 * M; Got g = tv_read(rel, 0, 0, 0); whole("quiet", g, 6 * M); CHECK(g.secs < 4, "quiet: %.1f s", g.secs); }
T_(a_pause_the_server_cuts_goes_on_when_played) { fresh(48 * M); S.takesMs = 800; whole("a pause", tv_read(rel, 0, 4 * M, 2500), 48 * M); }
T_(an_address_that_expired_is_asked_for_again) { fresh(24 * M); S.cuts = 1; S.cutAfter = 12 * M; /* the first address works until the cut (far past what waits between the two); from then on only newer ones do */
  Got g; memset(&g, 0, sizeof g); int s = tv_open(rel, 0, &g); pthread_mutex_lock(&sMu); S.minTok = S.tok + 1; pthread_mutex_unlock(&sMu);
  static unsigned char b[65536]; ssize_t k; while ((k = recv(s, b, sizeof b, 0)) > 0) { for (ssize_t i = 0; i < k; i++) if (b[i] != byte_at(g.got + i)) g.bad = 1; g.got += k; } close(s);
  whole("expired", g, 24 * M); CHECK(S.links >= 2, "the address was asked for %d time(s)", S.links); }
T_(a_server_back_in_two_seconds_goes_unnoticed) { fresh(24 * M); pthread_t a, b; S.takesMs = 0; pthread_create(&a, NULL, down_later, (void *)(intptr_t)150); pthread_create(&b, NULL, up_later, (void *)(intptr_t)2150);
  Got g = tv_read(rel, 0, 2 * M, 400); pthread_join(a, NULL); pthread_join(b, NULL); whole("two seconds away", g, 24 * M); }
T_(a_server_that_never_comes_back_is_told) { fresh(24 * M); pthread_t a; pthread_create(&a, NULL, down_later, (void *)(intptr_t)100); double t0 = now_s(); Got g; memset(&g, 0, sizeof g); int s = tv_open(rel, 0, &g);
  static unsigned char b[65536]; struct timeval tv = { 0, 200000 }; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv); double toldAt = 0; usleep(300000);
  while (now_s() - t0 < 12) { ssize_t k = recv(s, b, sizeof b, 0); if (k == 0) break; if (k > 0) g.got += k; if (!toldAt && hproxy_trouble(rel) == 2) { toldAt = now_s() - t0; break; } }
  pthread_join(a, NULL); close(s); CHECK(toldAt > 0, "never told"); CHECK(toldAt < 9, "told after %.1f s", toldAt); CHECK(g.got < 24 * M, "the whole file from a server that is gone?"); }
T_(a_server_down_at_the_start_is_told_soon) { fresh(6 * M); file_down(); Got g = tv_read(rel, 0, 0, 0); CHECK(g.got == 0, "%lld bytes from nowhere", g.got); CHECK(hproxy_trouble(rel) == 2, "trouble %d", hproxy_trouble(rel)); CHECK(g.secs < 5, "%.1f s to say so", g.secs); file_up(); }
T_(a_server_that_sends_again_clears_it) { fresh(24 * M); file_down(); tv_read(rel, 0, 0, 0); CHECK(hproxy_trouble(rel) == 2, "trouble %d", hproxy_trouble(rel)); file_up();
  Got g; memset(&g, 0, sizeof g); int s = tv_open(rel, 0, &g); static unsigned char b[65536]; recv(s, b, sizeof b, 0); usleep(100000); CHECK(hproxy_trouble(rel) == 0, "trouble %d while it plays", hproxy_trouble(rel)); close(s); }
T_(a_server_that_answers_nothing_is_told_in_one_wait) { fresh(6 * M); file_hole(); Got g = tv_read(rel, 0, 0, 0); CHECK(g.got == 0, "%lld bytes", g.got); CHECK(hproxy_trouble(rel) == 2, "trouble %d", hproxy_trouble(rel)); CHECK(g.secs < 1.7, "%.1f s, one wait for a connection is 0.7 s here", g.secs);
  /* another film on that same server: already known, a short look and no more */
  static int ud; hproxy_tap_url(link_, &TAP, &ud, rel, sizeof rel); g = tv_read(rel, 0, 0, 0); CHECK(hproxy_trouble(rel) == 2, "trouble %d for the second film", hproxy_trouble(rel)); CHECK(g.secs < 1.2, "%.1f s for the second film", g.secs); file_unhole();
  /* it takes connections again: used again at once, whatever was remembered */
  hproxy_tap_url(link_, &TAP, &ud, rel, sizeof rel); whole("back", tv_read(rel, 0, 0, 0), 6 * M); }
T_(a_server_that_stops_answering_in_the_film_is_told_in_time) { fresh(48 * M); pthread_t h; pthread_create(&h, NULL, hole_later, (void *)(intptr_t)100); Got g; memset(&g, 0, sizeof g); double t0 = now_s(), told = 0; int s = tv_open(rel, 0, &g); static unsigned char b[65536]; struct timeval tv = { 0, 100000 }; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv); usleep(300000);
  while (now_s() - t0 < 10) { ssize_t k = recv(s, b, sizeof b, 0); if (!k) break; if (hproxy_trouble(rel) == 2) { told = now_s() - t0; break; } } close(s); pthread_join(h, NULL); file_unhole(); CHECK(told > 0 && told < 3, "told after %.1f s", told); }
T_(another_file_behind_the_address_is_never_mixed_in) { fresh(24 * M); S.cuts = 1; S.cutAfter = 12 * M; int s; Got g; memset(&g, 0, sizeof g); s = tv_open(rel, 0, &g); pthread_mutex_lock(&sMu); S.len = 25 * M; pthread_mutex_unlock(&sMu);
  static unsigned char b[65536]; ssize_t k; while ((k = recv(s, b, sizeof b, 0)) > 0) g.got += k; close(s); CHECK(g.got == 12 * M, "%lld bytes: another file's went in", g.got); }
T_(a_server_without_ranges_is_not_mixed_in_either) { fresh(6 * M); S.cuts = 1; S.cutAfter = 2 * M; S.noRange = 1; Got g = tv_read(rel, 0, 0, 0); CHECK(g.got == 2 * M, "%lld bytes", g.got); CHECK(!g.bad, "bytes out of place"); }
T_(a_tv_that_leaves_leaves_no_connection_behind) { fresh(48 * M); int before = open_now(); Got g; memset(&g, 0, sizeof g); S.hushes = 1; S.hushAfter = M; int s = tv_open(rel, 0, &g); usleep(200000); close(s); double t0 = now_s(); while (open_now() > before && now_s() - t0 < 4) usleep(50000);
  CHECK(open_now() <= before, "%d connection(s) still open %.1f s after the TV left", open_now() - before, now_s() - t0); CHECK(now_s() - t0 < 2.5, "%.1f s to let it go", now_s() - t0); }
T_(the_subtitle_reader_sees_every_byte_once) { fresh(6 * M); S.cuts = 3; S.cutAfter = M + 9; whole("tapped", tv_read(rel, 0, 0, 0), 6 * M); usleep(100000);
  CHECK(TP.opens == 1, "opened %d times for one answer", TP.opens); CHECK(TP.closes == 1, "closed %d times", TP.closes); CHECK(TP.fed == 6 * M, "%lld bytes seen", TP.fed); CHECK(!TP.bad, "bytes out of place"); }

T_(the_converters_reader_hops_forward) { fresh(6 * M); static Reader r; memset(&r, 0, sizeof r); snprintf(r.url, sizeof r.url, "%s", link_); r.net = net_range_new(); r.cap = RING; r.ring = malloc(RING); r.size = -1; volatile int stop = 0; r.stop = &stop;
  unsigned char b[64]; CHECK(rd_read(&r, 0, b, 64) == 64 && b[0] == byte_at(0), "the first bytes");
  long long hop = (512 << 10) + (700 << 10); /* past what its first look brings, near enough to read through */ int k = rd_read(&r, hop, b, 64); CHECK(k == 64, "a hop of %lld KB ahead: %d", hop >> 10, k); if (k > 0) CHECK(b[0] == byte_at(hop) && b[63] == byte_at(hop + 63), "bytes out of place"); net_range_free(r.net); free(r.ring); }
T_(a_house_without_internet_is_not_taken_for_a_lost_server) { fresh(24 * M); Got g; memset(&g, 0, sizeof g); int s = tv_open(rel, 0, &g); usleep(100000); house_down(); double t0 = now_s(); int worst = 0; static unsigned char b[65536]; struct timeval tv = { 0, 100000 }; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  while (g.got < 24 * M && now_s() - t0 < 14) { if (now_s() - t0 > 4) house_up(); ssize_t k = recv(s, b, sizeof b, 0); if (!k) break; if (k > 0) { for (ssize_t i = 0; i < k; i++) if (b[i] != byte_at(g.got + i)) g.bad = 1; g.got += k; } if (hproxy_trouble(rel) > worst) worst = hproxy_trouble(rel); }
  close(s); house_up(); CHECK(worst == 1, "trouble went to %d", worst); CHECK(g.got == 24 * M, "%lld of %d bytes once the house was back", g.got, 24 * M); CHECK(!g.bad, "bytes out of place"); }
/* a moment without internet while the TV asks (a seek): the address that leads to every copy must not be held against it afterwards, it needs its seconds to make a link */
T_(a_blip_of_the_house_is_not_held_against_the_addon) { fresh(6 * M); house_down(); tv_read(rel, 0, 0, 0); house_up(); S.linkMs = 900; whole("after the blip", tv_read(rel, 0, 0, 0), 6 * M); static int ud; hproxy_tap_url(link_, &TAP, &ud, rel, sizeof rel); whole("another copy, after the blip", tv_read(rel, 0, 0, 0), 6 * M); }
/* bytes without an end (a live one sent as it comes): silence there is not a file cut short */
T_(a_stream_without_a_length_is_not_hurried) { fresh(6 * M); S.noLen = 1; S.hushes = 1; S.hushAfter = 2 * M; S.hushMs = 1800; Got g = tv_read(rel, 0, 0, 0); CHECK(g.got == 6 * M, "%lld bytes: cut in its silence", g.got); }

static void run(const char *name, void (*fn)(void), const char *only) { if (only && !strstr(name, only)) return; nTest++; int f = failed; double t = now_s(); fn(); printf("%s %s (%.1f s)\n", failed == f ? "ok  " : "FAIL", name, now_s() - t); fflush(stdout); usleep(50000); }
#define RUN(n) run(#n, n, argc > 1 ? argv[1] : NULL)
int main(int argc, char **argv) {
  if (!getenv("SB_RELAY_TESTLOG")) freopen("/dev/null", "w", stderr);
  linkPort = listen_on(0, serve_link, &linkSock); filePort = listen_on(0, serve_file, &fileSock); snprintf(link_, sizeof link_, "http://127.0.0.1:%d/play/film.mkv", linkPort);
  RUN(a_healthy_server_passes_the_file_through);
  RUN(a_cut_in_the_middle_goes_unnoticed);
  RUN(many_cuts_go_unnoticed);
  RUN(a_cut_after_a_seek_goes_on_from_the_right_byte);
  RUN(a_server_gone_quiet_is_asked_again);
  RUN(a_pause_the_server_cuts_goes_on_when_played);
  RUN(an_address_that_expired_is_asked_for_again);
  RUN(a_server_back_in_two_seconds_goes_unnoticed);
  RUN(a_server_that_never_comes_back_is_told);
  RUN(a_server_down_at_the_start_is_told_soon);
  RUN(a_server_that_sends_again_clears_it);
  RUN(a_server_that_answers_nothing_is_told_in_one_wait);
  RUN(a_server_that_stops_answering_in_the_film_is_told_in_time);
  RUN(another_file_behind_the_address_is_never_mixed_in);
  RUN(a_server_without_ranges_is_not_mixed_in_either);
  RUN(a_tv_that_leaves_leaves_no_connection_behind);
  RUN(the_subtitle_reader_sees_every_byte_once);
  RUN(the_converters_reader_hops_forward);
  RUN(a_house_without_internet_is_not_taken_for_a_lost_server);
  RUN(a_blip_of_the_house_is_not_held_against_the_addon);
  RUN(a_stream_without_a_length_is_not_hurried);
  printf("%d tests, %d failed checks\n", nTest, failed); return failed != 0; }
