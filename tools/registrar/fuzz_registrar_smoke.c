/* Digger Reloaded
   Copyright (c) Maksym Sobolyev <sobomax@sippysoft.com> */

/*
 * Fixed-input smoke driver for the NetSim registrar fuzz harness
 * (fuzz_registrar.c): no fuzzing, no mutation.
 *
 * Each scenario of rt_scenario.c (registrar_test's) is framed as one
 * stream, the harness's input: a step's time as records with no payload
 * (each moves the clock on by one of fuzz_reg_steps_ms[], then has
 * netsim_sip_run() called), then its REGISTER as a record of its own. The
 * stream goes to the same LLVMFuzzerTestOneInput() the libFuzzer target
 * has, one netsim_sip for it all, and an observer checks every record the
 * harness takes: its peer, payload, offset, order and virtual time; and,
 * at the last record of each step, what netsim_sip sent and its events
 * and bindings, as registrar_test does (rt_step_check()). Then:
 *
 *   - every prefix of one scenario's stream: whole records, then a cut
 *     one (framing only);
 *   - a REGISTER from an IPv6 peer (dropped);
 *   - payloads of FUZZ_REG_MAX_PAYLOAD and none, and streams ended by an
 *     oversized one or by an IPv6 header cut short.
 *
 * Usage: fuzz_registrar_smoke [-v] [-o DIR | -c DIR]
 *   -v      netsim_sip's log, to stderr
 *   -o DIR  write the streams (the seeds, <scenario>.stream) into DIR
 *   -c DIR  check that DIR's seeds are the streams, byte for byte
 * Exit status 0 if all is as expected (PASS, XFAIL or LIMIT), 1 otherwise.
 */

#include "netsim_sip_internal.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

#include "digger_log.h"
#include "fuzz_registrar.h"
#include "rt_clock.h"
#include "rt_scenario.h"

struct peer {
  bool v6;
  const char *host;
  uint16_t port;
};

/* The scenarios' (RT_PEERS of them), then the IPv6 one */
static const struct peer peers[RT_PEERS + 1] = {
  {false, RT_PEER_HOST, RT_PEER_PORT0},
  {false, RT_PEER_HOST, RT_PEER_PORT0 + 1},
  {true, "2001:db8::20", 5070},
};
#define PEER_V6 (&peers[RT_PEERS])

struct rec {
  const struct peer *pp;
  uint8_t flags;
  size_t len;           /* of its payload */
  size_t start;         /* the offset of its length prefix */
  size_t hdr_end;       /* of its payload */
  size_t end;
  size_t nff;           /* 255 bytes in its length prefix */
  uint64_t now_ms;      /* the virtual time it's to be handed in at */
  /* The scenario step (its repeat) whose last record it is, if it is */
  const struct rt_step *checkp;
  size_t stepi;
  unsigned int rep;
};

struct stream {
  uint8_t *buf;
  size_t len;
  struct rec *recs;
  size_t nrecs;
  uint64_t now_ms;      /* after its last record */
};

/* What the observer expects of the input being run */
static struct {
  const struct stream *s;
  const uint8_t *input;
  size_t nexpect;
  size_t trunc_len;     /* the payload length of the last record */
  size_t len;           /* the input's */
  bool loose;           /* records past a cut length prefix may follow */
  bool expect_peer;
  /* Scenario checks: the scenario, what came of its step so far */
  const struct rt_scenario *scp;
  struct rt_observed obs;
  struct rt_totals *totp;
  size_t nseen;
  struct netsim_sip *sp;
  bool failed;
} want;

static bool verbose;

static void
die(const char *fmt, ...)
{
  va_list ap;

  va_start(ap, fmt);
  fprintf(stderr, "smoke: FAIL: ");
  vfprintf(stderr, fmt, ap);
  fprintf(stderr, "\n");
  va_end(ap);
  exit(1);
}

static void
check(bool cond, const char *what, size_t index)
{

  if (!cond) {
    fprintf(stderr, "smoke: FAIL: record %zu: %s\n", index, what);
    want.failed = true;
  }
}

static bool
peer_is(const struct peer *pp, const netsim_sockaddr_t *addrp)
{
  uint8_t abuf[16];

  if (inet_pton(pp->v6 ? AF_INET6 : AF_INET, pp->host, abuf) != 1)
    die("bad peer %s", pp->host);
  if (pp->v6) {
    const struct sockaddr_in6 *sin6 = (const struct sockaddr_in6 *)&addrp->ss;

    return (sin6->sin6_family == AF_INET6 && addrp->len == sizeof(*sin6) &&
      ntohs(sin6->sin6_port) == pp->port &&
      memcmp(&sin6->sin6_addr, abuf, 16) == 0);
  } else {
    const struct sockaddr_in *sin = (const struct sockaddr_in *)&addrp->ss;

    return (sin->sin_family == AF_INET && addrp->len == sizeof(*sin) &&
      ntohs(sin->sin_port) == pp->port &&
      memcmp(&sin->sin_addr, abuf, 4) == 0);
  }
}

/* The peer (its index in peers[]) a packet was sent to, nitems(peers) for
   none of them */
static unsigned int
sent_peer(const netsim_sockaddr_t *addrp)
{
  unsigned int i;

  for (i = 0; i < sizeof(peers) / sizeof(peers[0]); i++) {
    if (peer_is(&peers[i], addrp))
      return (i);
  }
  return (i);
}

static void
observe(const struct fuzz_reg_dispatch *dp)
{
  const struct rec *r;
  size_t len, i;
  char why[256];

  check(dp->index == want.nseen, "out of order", dp->index);
  want.nseen++;
  check(dp->offset + dp->len <= want.len, "payload out of input", dp->index);
  if (dp->index >= want.nexpect) {
    check(want.loose, "unexpected record", dp->index);
    return;
  }
  r = &want.s->recs[dp->index];
  len = (dp->index + 1 == want.nexpect) ? want.trunc_len : r->len;
  if (dp->index == 0)
    want.sp = dp->sp;
  check(dp->sp != NULL && dp->sp == want.sp, "netsim_sip not shared",
    dp->index);
  check(peer_is(r->pp, dp->peer), "peer", dp->index);
  check(dp->offset == r->hdr_end, "payload offset", dp->index);
  check(dp->len == len, "payload length", dp->index);
  check(len == 0 || memcmp(want.input + dp->offset,
    want.s->buf + r->hdr_end, len) == 0, "payload bytes", dp->index);
  check(dp->now_ms == r->now_ms, "virtual time", dp->index);
  check(dp->run, "netsim_sip_run() failed", dp->index);
  check(fuzz_reg_last.expect_peer == want.expect_peer, "expected peer_user",
    dp->index);
  check(fuzz_reg_net_nsent_all() == fuzz_reg_net_nsent(),
    "more sent than kept", dp->index);
  if (want.scp == NULL)
    return;
  for (i = 0; i < fuzz_reg_net_nsent(); i++) {
    const struct fuzz_reg_sent *sentp = fuzz_reg_net_sent(i);

    rt_observe_response(&want.obs, sentp->buf, sentp->len,
      sent_peer(&sentp->to));
  }
  for (i = 0; i < dp->nevents; i++)
    rt_observe_event(&want.obs, &dp->events[i]);
  if (r->checkp != NULL) {
    bool matched;

    matched = rt_step_check(r->checkp, r->rep, &want.obs, dp->sp, dp->now_ms,
      why, sizeof(why));
    rt_report(want.totp, want.scp->name, r->stepi, r->rep, r->checkp,
      rt_step_verdict(r->checkp, matched), why);
    memset(&want.obs, '\0', sizeof(want.obs));
  }
}

static void
put(struct stream *s, const void *p, size_t len)
{
  uint8_t *nb = realloc(s->buf, s->len + len + 1);

  if (nb == NULL)
    die("out of memory");
  s->buf = nb;
  if (len > 0)
    memcpy(s->buf + s->len, p, len);
  s->len += len;
}

/* Append one record: rfz length prefix, flags, address, port, payload;
   the time step is fuzz_reg_steps_ms[stepx] */
static struct rec *
add_record(struct stream *s, const struct peer *pp, unsigned int stepx,
  bool expect_peer, const void *payload, size_t len)
{
  uint8_t hdr[FUZZ_REG_REC_HDR_V6];
  const size_t alen = pp->v6 ? 16 : 4;
  const size_t hlen = 1 + alen + 2;
  size_t n = hlen + len - 1;    /* the record's size - 1 */
  struct rec *r;

  if (stepx > FUZZ_REG_F_STEP_MASK)
    die("time step %u", stepx);
  r = realloc(s->recs, (s->nrecs + 1) * sizeof(*r));
  if (r == NULL)
    die("out of memory");
  s->recs = r;
  r = &s->recs[s->nrecs++];
  memset(r, '\0', sizeof(*r));
  r->pp = pp;
  r->len = len;
  r->start = s->len;
  r->nff = n / 255;
  for (; n >= 255; n -= 255)
    put(s, "\xff", 1);
  hdr[0] = (uint8_t)n;
  put(s, hdr, 1);
  r->flags = (uint8_t)((pp->v6 ? FUZZ_REG_F_IPV6 : 0) |
    (stepx << FUZZ_REG_F_STEP_SHIFT) | (expect_peer ? FUZZ_REG_F_EXPECT_PEER :
    0));
  hdr[0] = r->flags;
  if (inet_pton(pp->v6 ? AF_INET6 : AF_INET, pp->host, hdr + 1) != 1)
    die("bad peer %s", pp->host);
  hdr[1 + alen] = (uint8_t)(pp->port >> 8);
  hdr[2 + alen] = (uint8_t)pp->port;
  put(s, hdr, hlen);
  r->hdr_end = s->len;
  put(s, payload, len);
  r->end = s->len;
  s->now_ms += fuzz_reg_steps_ms[stepx];
  r->now_ms = s->now_ms;
  return (r);
}

/* Records of no payload for time passed, ms in all, the largest steps
   first; the last of them */
static struct rec *
add_time(struct stream *s, const struct peer *pp, uint64_t ms,
  bool expect_peer)
{
  struct rec *r = NULL;
  unsigned int stepx;

  for (stepx = FUZZ_REG_F_STEP_MASK; ms > 0; stepx--) {
    while (fuzz_reg_steps_ms[stepx] != 0 && ms >= fuzz_reg_steps_ms[stepx]) {
      r = add_record(s, pp, stepx, expect_peer && s->nrecs == 0, "", 0);
      ms -= fuzz_reg_steps_ms[stepx];
    }
  }
  return (r);
}

static void
stream_free(struct stream *s)
{

  free(s->buf);
  free(s->recs);
  memset(s, '\0', sizeof(*s));
}

/* A scenario as one stream: each step's time, then its REGISTER (if it has
   one, from its peer) */
static void
scenario_stream(const struct rt_scenario *scp, struct stream *s)
{
  char msg[RT_MSG_BUFSIZE];
  size_t stepi, len;
  unsigned int rep;
  struct rec *r;

  memset(s, '\0', sizeof(*s));
  s->now_ms = RT_CLOCK_START_MS;
  for (stepi = 0; stepi < scp->nsteps; stepi++) {
    const struct rt_step *stp = &scp->steps[stepi];
    const struct peer *pp = &peers[stp->peer];

    for (rep = 1; rep <= rt_step_repeats(stp); rep++) {
      r = add_time(s, pp, stp->advance_ms, scp->expect_alice);
      len = rt_step_render(scp, stepi, rep, msg, sizeof(msg));
      if (len != 0 || r == NULL)
        r = add_record(s, pp, 0, scp->expect_alice && s->nrecs == 0, msg,
          len);
      r->checkp = stp;
      r->stepi = stepi;
      r->rep = rep;
    }
  }
}

/*
 * Run the first len bytes of s; expect nexpect records, the last trunc_len
 * long. With loose set, more records may follow (only bounds checked) and
 * consumption is only checked against len.
 */
static void
run(const char *name, const struct stream *s, size_t len, size_t nexpect,
  size_t trunc_len, size_t consumed, bool loose, bool expect_peer,
  const struct rt_scenario *scp, struct rt_totals *totp)
{
  uint8_t *copy = malloc(len > 0 ? len : 1);

  if (copy == NULL)
    die("out of memory");
  if (len > 0)
    memcpy(copy, s->buf, len);
  memset(&want, '\0', sizeof(want));
  want.s = s;
  want.input = copy;
  want.nexpect = nexpect;
  want.trunc_len = trunc_len;
  want.len = len;
  want.loose = loose;
  want.expect_peer = expect_peer;
  want.scp = scp;
  want.totp = totp;
  fuzz_reg_observe = observe;
  LLVMFuzzerTestOneInput(copy, len);
  fuzz_reg_observe = NULL;
  free(copy);
  if (loose ? want.nseen < nexpect : want.nseen != nexpect)
    die("%s, %zu bytes: %zu records taken, expected %zu", name, len,
      want.nseen, nexpect);
  if (fuzz_reg_last.ndispatched != want.nseen ||
      fuzz_reg_last.consumed > len ||
      (!loose && fuzz_reg_last.consumed != consumed))
    die("%s, %zu bytes: consumed %zu, expected %zu", name, len,
      fuzz_reg_last.consumed, consumed);
  if (want.failed)
    die("%s, %zu bytes: record check failed", name, len);
}

static void
run_whole(const char *name, const struct stream *s, bool expect_peer,
  const struct rt_scenario *scp, struct rt_totals *totp)
{

  run(name, s, s->len, s->nrecs,
    s->nrecs > 0 ? s->recs[s->nrecs - 1].len : 0, s->len, false, expect_peer,
    scp, totp);
}

/*
 * Every prefix of s: whole records, then a cut one. As in rfz_get_chunk(),
 * a length prefix with q 255 bytes is only read whole if more than 256 * q
 * bytes remain; otherwise it stops early and the rest of the input is read
 * as other, shorter records (loose).
 */
static void
run_prefixes(const char *name, const struct stream *s, bool expect_peer)
{
  size_t ntrunc = 0, nloose = 0;

  for (size_t cut = 0; cut <= s->len; cut++) {
    size_t n = 0, last = 0, consumed = 0;
    bool loose = false;

    for (size_t i = 0; i < s->nrecs; i++) {
      const struct rec *r = &s->recs[i];

      if (cut >= r->end) {
        n++;
        last = r->len;
        consumed = r->end;
        /* The loop stops when at most one byte is left */
        if (cut - r->end <= 1)
          break;
      } else {
        if (cut - r->start <= 256 * r->nff) {
          loose = true;
          nloose++;
        } else if (cut >= r->hdr_end) {
          n++;
          last = cut - r->hdr_end;
          consumed = cut;
          ntrunc++;
        }
        break;
      }
    }
    run(name, s, cut, n, last, consumed, loose, expect_peer, NULL, NULL);
  }
  fprintf(stderr, "smoke: %s: %zu prefixes OK (%zu with a cut last record, "
    "%zu with a cut length prefix)\n", name, s->len + 1, ntrunc, nloose);
}

/* A REGISTER from the IPv6 peer */
static void
ipv6_stream(struct stream *s)
{
  static const char reg[] =
    "REGISTER sip:" RT_REGISTRAR_HOST " SIP/2.0\r\n"
    "Via: SIP/2.0/UDP [2001:db8::20]:5070;branch=z9hG4bK-rt-v6\r\n"
    "Max-Forwards: 70\r\n"
    "From: <sip:alice@" RT_PEER_HOST ">;tag=v6\r\n"
    "To: <sip:alice@" RT_PEER_HOST ">\r\n"
    "Call-ID: rt-v6\r\n"
    "CSeq: 1 REGISTER\r\n"
    "Contact: <sip:alice@" RT_PEER_HOST ":5062>;expires=300\r\n"
    "Content-Length: 0\r\n\r\n";

  memset(s, '\0', sizeof(*s));
  s->now_ms = RT_CLOCK_START_MS;
  add_record(s, PEER_V6, 0, false, reg, sizeof(reg) - 1);
}

static void
run_ipv6(struct rt_totals *totp)
{
  static const struct rt_step step = {
    .what = "alice registers from an IPv6 peer: dropped",
    .user = "alice",
    .binding = RT_BINDING_NONE,
    .nbound = RT_SOME(0),
    .limit = "netsim_sip takes IPv4 packets only (sockaddr_to_tm_addr()): "
      "netsim_sip_handle_packet() drops one from an IPv6 peer, with no "
      "response, event or log",
  };
  static const struct rt_scenario sc = {"ipv6-peer", "IPv6 source", false,
    &step, 1};
  struct stream s;

  ipv6_stream(&s);
  s.recs[0].checkp = &step;
  s.recs[0].rep = 1;
  run_whole(sc.name, &s, false, &sc, totp);
  stream_free(&s);
}

static void
run_limits(void)
{
  static uint8_t big[FUZZ_REG_MAX_PAYLOAD + 1];
  struct stream s = {0};

  memset(big, 'A', sizeof(big));
  s.now_ms = RT_CLOCK_START_MS;
  add_record(&s, &peers[0], 0, false, big, FUZZ_REG_MAX_PAYLOAD);
  add_record(&s, PEER_V6, 1, false, big, 0);
  add_record(&s, PEER_V6, 2, false, big, FUZZ_REG_MAX_PAYLOAD);
  run_whole("limit records (4096, 0, 4096 bytes)", &s, false, NULL, NULL);
  stream_free(&s);

  s.now_ms = RT_CLOCK_START_MS;
  add_record(&s, PEER_V6, 0, false, big, 10);
  add_record(&s, &peers[0], 0, false, big, FUZZ_REG_MAX_PAYLOAD + 1);
  add_record(&s, PEER_V6, 0, false, big, 10);
  /* The oversized record ends the stream */
  run("oversized record", &s, s.len, 1, 10, s.recs[0].end, false, false,
    NULL, NULL);
  stream_free(&s);

  /* A header shorter than its address family needs ends the stream */
  s.now_ms = RT_CLOCK_START_MS;
  add_record(&s, &peers[0], 0, false, big, 10);
  put(&s, "\x07\x01\x20\x01\x0d\xb8\x00\x00\x00\x00", 10);
  run("short IPv6 header", &s, s.len, 1, 10, s.recs[0].end, false, false,
    NULL, NULL);
  stream_free(&s);
  fprintf(stderr, "smoke: size limits OK\n");
}

static void
seed_path(char *path, size_t pathlen, const char *dir, const char *name)
{
  int blen;

  blen = snprintf(path, pathlen, "%s/%s.stream", dir, name);
  if (blen < 0 || (size_t)blen >= pathlen)
    die("%s/%s: path too long", dir, name);
}

static void
seed_save(const char *dir, const char *name, const struct stream *s)
{
  char path[4096];
  FILE *fp;

  seed_path(path, sizeof(path), dir, name);
  fp = fopen(path, "wb");
  if (fp == NULL || fwrite(s->buf, 1, s->len, fp) != s->len ||
      fclose(fp) != 0)
    die("cannot write %s", path);
}

/* Whether DIR's seed is the stream, byte for byte */
static bool
seed_same(const char *dir, const char *name, const struct stream *s)
{
  char path[4096];
  uint8_t *buf;
  FILE *fp;
  size_t got;
  bool same;

  seed_path(path, sizeof(path), dir, name);
  fp = fopen(path, "rb");
  if (fp == NULL) {
    fprintf(stderr, "smoke: FAIL: no seed %s\n", path);
    return (false);
  }
  buf = malloc(s->len + 1);
  if (buf == NULL)
    die("out of memory");
  got = fread(buf, 1, s->len + 1, fp);
  if (ferror(fp))
    die("cannot read %s", path);
  fclose(fp);
  same = got == s->len && memcmp(buf, s->buf, s->len) == 0;
  free(buf);
  if (!same)
    fprintf(stderr, "smoke: FAIL: %s is not the %s stream (make seeds)\n",
      path, name);
  return (same);
}

int
main(int argc, char **argv)
{
  const char *outdir = NULL, *checkdir = NULL;
  struct rt_totals tot;
  struct stream s;
  bool ok = true;
  int argi = 1;
  size_t i;

  setvbuf(stdout, NULL, _IOLBF, 0);
  if (argi < argc && strcmp(argv[argi], "-v") == 0) {
    verbose = true;
    argi++;
  }
  if (argi + 1 < argc && strcmp(argv[argi], "-o") == 0)
    outdir = argv[argi + 1];
  else if (argi + 1 < argc && strcmp(argv[argi], "-c") == 0)
    checkdir = argv[argi + 1];
  else if (argi != argc)
    argi = -1;
  if (argi < 0 || (argi < argc && argi + 2 != argc)) {
    fprintf(stderr, "usage: %s [-v] [-o DIR | -c DIR]\n", argv[0]);
    return (2);
  }
  /* fuzz_registrar.c's log, to /dev/null unless set here */
  if (verbose)
    digger_log = stderr;
  memset(&tot, '\0', sizeof(tot));
  for (i = 0; i < rt_nscenarios; i++) {
    const struct rt_scenario *scp = &rt_scenarios[i];

    scenario_stream(scp, &s);
    fprintf(stderr, "smoke: %s (%zu records, %zu bytes):\n", scp->name,
      s.nrecs, s.len);
    run_whole(scp->name, &s, scp->expect_alice, scp, &tot);
    if (outdir != NULL)
      seed_save(outdir, scp->name, &s);
    if (checkdir != NULL)
      ok = seed_same(checkdir, scp->name, &s) && ok;
    if (strcmp(scp->name, "register") == 0)
      run_prefixes(scp->name, &s, scp->expect_alice);
    stream_free(&s);
  }
  run_ipv6(&tot);
  ipv6_stream(&s);
  if (outdir != NULL)
    seed_save(outdir, "ipv6-peer", &s);
  if (checkdir != NULL)
    ok = seed_same(checkdir, "ipv6-peer", &s) && ok;
  stream_free(&s);
  run_limits();
  return (rt_totals_report("fuzz_registrar_smoke", &tot, ok) ? 0 : 1);
}
