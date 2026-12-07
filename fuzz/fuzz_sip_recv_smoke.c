/*
 * Fixed-input smoke driver for the SIP receive-path fuzz harness.
 *
 * Wraps fixed local SIP messages (the .raw samples used by the POSIX test
 * suite) in the harness's record framing, without changing the message
 * bytes, and passes the streams to the same LLVMFuzzerTestOneInput() the
 * libFuzzer target uses. An observer checks every record the harness
 * dispatches to usipy_sip_tm_handle_incoming(): the decoded peer address
 * and port, the packet bytes and length, the record order and that one
 * TM is shared by all records of an input. Streams checked:
 *
 *   - each file alone, alternating between two fixed peers;
 *   - all files in one stream from the two peers in turn;
 *   - every prefix of that stream (truncated final record);
 *   - payloads at the size limit and an oversized record.
 *
 * This performs no fuzzing and no mutation. With -o DIR it also writes
 * the framed streams (one per file plus multi.stream) into DIR, for
 * running the libFuzzer binary on fixed inputs.
 *
 * Usage: usipy_fuzz_sip_recv_smoke [-o DIR] <file> [<file> ...]
 */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

#include "fuzz_sip_recv.h"

struct peer {
    int v6;
    const char *host;
    uint16_t port;
    int later;			/* FUZZ_SIP_REC_F_LATER */
    int replace;		/* FUZZ_SIP_REC_F_REPLACE */
};

static const struct peer peers[2] = {
    {0, "192.0.2.10", 5060, 0, 0},
    {1, "2001:db8::20", 5070, 0, 0},
};
#ifdef FUZZ_SIP_RECV_REGISTRAR
static const struct peer later_peer = {0, "192.0.2.10", 5060, 1, 0};
static const struct peer replace_peers[2] = {
    {0, "192.0.2.10", 5060, 0, 1},
    {1, "2001:db8::20", 5070, 0, 1},
};
#endif

struct rec {
    const struct peer *peer;
    const uint8_t *payload;
    size_t len;
    size_t start;		/* offset of the length prefix */
    size_t hdr_end;		/* offset of the payload */
    size_t end;
    size_t nff;			/* 255 bytes in the length prefix */
};

struct stream {
    uint8_t *buf;
    size_t len;
    struct rec recs[64];
    size_t nrecs;
};

/* What the observer expects for the input being run. */
static struct {
    const struct stream *s;
    size_t nexpect;
    size_t trunc_len;		/* payload length of the last record */
    size_t len;			/* input length */
    int loose;			/* later records come from a cut prefix */
    size_t nseen;
    struct usipy_sip_tm *tm;
    int failed;
    int verbose;
} want;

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
check(int cond, const char *what, size_t index)
{
    if (!cond) {
        fprintf(stderr, "smoke: FAIL: record %zu: %s\n", index, what);
        want.failed = 1;
    }
}

static void
observe(const struct fuzz_sip_dispatch *ev)
{
    const struct usipy_sip_tm_handle_incoming_in *hin = ev->hin;
    const struct rec *r;
    size_t len;

    check(ev->index == want.nseen, "out of order", ev->index);
    want.nseen++;
    check(ev->offset + hin->len <= want.len, "payload out of input",
      ev->index);
    if (ev->index >= want.nexpect) {
        check(want.loose, "unexpected record", ev->index);
        return;
    }
    r = &want.s->recs[ev->index];
    len = (ev->index + 1 == want.nexpect) ? want.trunc_len : r->len;
    if (ev->index == 0)
        want.tm = hin->tm;
    check(hin->tm != NULL && hin->tm == want.tm, "TM not shared", ev->index);
    check(hin->peer->af == (r->peer->v6 ? AF_INET6 : AF_INET), "peer af",
      ev->index);
    check(hin->peer->port == r->peer->port, "peer port", ev->index);
    check(hin->peer->transport == USIPY_SIP_TM_TRANSPORT_UDP,
      "peer transport", ev->index);
    check(hin->peer->host.l == strlen(r->peer->host) &&
      memcmp(hin->peer->host.s.ro, r->peer->host, hin->peer->host.l) == 0,
      "peer host", ev->index);
    check(ev->offset == r->hdr_end, "payload offset", ev->index);
    check(hin->len == len, "payload length", ev->index);
    check(hin->buf != NULL && (len == 0 ||
      memcmp(hin->buf, r->payload, len) == 0), "payload bytes", ev->index);
    check(ev->rval == USIPY_SIP_TM_OK || ev->rval == ev->hout->error,
      "result mismatch", ev->index);
    if (want.verbose) {
        fprintf(stderr, "smoke:   record %zu: peer %s%s%s:%u, %zu bytes "
          "unchanged, rval %d\n", ev->index, r->peer->v6 ? "[" : "",
          r->peer->host, r->peer->v6 ? "]" : "", (unsigned)hin->peer->port,
          hin->len, ev->rval);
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

/* Append one record: rfz length prefix, flags, address, port, payload. */
static void
add_record(struct stream *s, const struct peer *pp, const uint8_t *payload,
  size_t len)
{
    uint8_t hdr[FUZZ_SIP_REC_HDR_V6];
    const size_t alen = pp->v6 ? 16 : 4;
    const size_t hlen = 1 + alen + 2;
    size_t n = hlen + len - 1;	/* encoded value is the record size - 1 */
    struct rec *r;

    if (s->nrecs == sizeof(s->recs) / sizeof(s->recs[0]))
        die("too many records");
    r = &s->recs[s->nrecs++];
    r->peer = pp;
    r->payload = payload;
    r->len = len;
    r->start = s->len;
    r->nff = n / 255;
    for (; n >= 255; n -= 255)
        put(s, "\xff", 1);
    hdr[0] = (uint8_t)n;
    put(s, hdr, 1);
    hdr[0] = (pp->v6 ? FUZZ_SIP_REC_F_IPV6 : 0) |
      (pp->later ? FUZZ_SIP_REC_F_LATER : 0) |
      (pp->replace ? FUZZ_SIP_REC_F_REPLACE : 0);
    if (inet_pton(pp->v6 ? AF_INET6 : AF_INET, pp->host, hdr + 1) != 1)
        die("bad peer %s", pp->host);
    hdr[1 + alen] = (uint8_t)(pp->port >> 8);
    hdr[2 + alen] = (uint8_t)pp->port;
    put(s, hdr, hlen);
    r->hdr_end = s->len;
    put(s, payload, len);
    r->end = s->len;
}

static void
stream_free(struct stream *s)
{
    free(s->buf);
    memset(s, '\0', sizeof(*s));
}

/*
 * Run the first len bytes of s; expect nexpect records, the last trunc_len
 * long. With loose set, more records may follow (only bounds checked) and
 * consumption is only checked against len.
 */
static void
run(const char *name, const struct stream *s, size_t len, size_t nexpect,
  size_t trunc_len, size_t consumed, int loose, int verbose)
{
    uint8_t *copy = malloc(len > 0 ? len : 1);

    if (copy == NULL)
        die("out of memory");
    if (len > 0)
        memcpy(copy, s->buf, len);
    memset(&want, '\0', sizeof(want));
    want.s = s;
    want.nexpect = nexpect;
    want.trunc_len = trunc_len;
    want.len = len;
    want.loose = loose;
    want.verbose = verbose;
    fuzz_sip_recv_observe = observe;
    LLVMFuzzerTestOneInput(copy, len);
    fuzz_sip_recv_observe = NULL;
    free(copy);
    if (loose ? want.nseen < nexpect : want.nseen != nexpect)
        die("%s, %zu bytes: %zu records dispatched, expected %zu", name, len,
          want.nseen, nexpect);
    if (fuzz_sip_recv_last.ndispatched != want.nseen ||
      fuzz_sip_recv_last.consumed > len ||
      (!loose && fuzz_sip_recv_last.consumed != consumed))
        die("%s, %zu bytes: consumed %zu, expected %zu", name, len,
          fuzz_sip_recv_last.consumed, consumed);
    if (want.failed)
        die("%s, %zu bytes: record check failed", name, len);
}

static void
run_whole(const char *name, const struct stream *s, int verbose)
{
    run(name, s, s->len, s->nrecs,
      s->nrecs > 0 ? s->recs[s->nrecs - 1].len : 0, s->len, 0, verbose);
}

/*
 * Every prefix of s: complete records, then a truncated final one. As in
 * rfz_get_chunk(), a length prefix with q 255 bytes is only read whole
 * if more than 256 * q bytes remain; otherwise it stops early and the
 * rest of the input is read as other, shorter records (loose).
 */
static void
run_prefixes(const char *name, const struct stream *s)
{
    size_t ntrunc = 0, nloose = 0;

    for (size_t cut = 0; cut <= s->len; cut++) {
        size_t n = 0, last = 0, consumed = 0;
        int loose = 0;

        for (size_t i = 0; i < s->nrecs; i++) {
            const struct rec *r = &s->recs[i];

            if (cut >= r->end) {
                n++;
                last = r->len;
                consumed = r->end;
                /* The loop stops when at most one byte is left. */
                if (cut - r->end <= 1)
                    break;
            } else {
                if (cut - r->start <= 256 * r->nff) {
                    loose = 1;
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
        run(name, s, cut, n, last, consumed, loose, 0);
    }
    fprintf(stderr, "smoke: %s: %zu prefixes OK (%zu with a truncated "
      "final record, %zu with a cut length prefix)\n", name, s->len + 1,
      ntrunc, nloose);
}

static uint8_t *
load(const char *path, size_t *lenp)
{
    FILE *fp = fopen(path, "rb");
    uint8_t *buf = NULL;
    size_t len = 0, got;

    if (fp == NULL)
        die("cannot open %s", path);
    do {
        uint8_t *nb = realloc(buf, len + 4096);

        if (nb == NULL)
            die("out of memory");
        buf = nb;
        got = fread(buf + len, 1, 4096, fp);
        len += got;
    } while (got > 0);
    if (ferror(fp))
        die("cannot read %s", path);
    fclose(fp);
    if (len > FUZZ_SIP_MAX_PAYLOAD)
        die("%s: %zu bytes, more than %d", path, len, FUZZ_SIP_MAX_PAYLOAD);
    *lenp = len;
    return (buf);
}

static void
save(const char *dir, const char *name, const struct stream *s)
{
    char path[4096];
    FILE *fp;

    if (dir == NULL)
        return;
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    fp = fopen(path, "wb");
    if (fp == NULL || fwrite(s->buf, 1, s->len, fp) != s->len ||
      fclose(fp) != 0)
        die("cannot write %s", path);
}

static void
run_limits(void)
{
    static uint8_t big[FUZZ_SIP_MAX_PAYLOAD + 1];
    struct stream s = {0};

    memset(big, 'A', sizeof(big));
    add_record(&s, &peers[0], big, FUZZ_SIP_MAX_PAYLOAD);
    add_record(&s, &peers[1], big, 0);
    add_record(&s, &peers[1], big, FUZZ_SIP_MAX_PAYLOAD);
    run_whole("limit records (2048, 0, 2048 bytes)", &s, 0);
    stream_free(&s);

    add_record(&s, &peers[1], big, 10);
    add_record(&s, &peers[0], big, FUZZ_SIP_MAX_PAYLOAD + 1);
    add_record(&s, &peers[1], big, 10);
    /* The oversized record ends the stream. */
    run("oversized record", &s, s.len, 1, 10, s.recs[0].end, 0, 0);
    stream_free(&s);

    /* A header shorter than its address family needs ends the stream. */
    add_record(&s, &peers[0], big, 10);
    put(&s, "\x07\x01\x20\x01\x0d\xb8\x00\x00\x00\x00", 10);
    run("short IPv6 header", &s, s.len, 1, 10, s.recs[0].end, 0, 0);
    stream_free(&s);
    fprintf(stderr, "smoke: size limits OK\n");
}

int
main(int argc, char **argv)
{
    const char *outdir = NULL;
    struct stream multi = {0};
    uint8_t *bufs[64];
    int argi = 1, nfiles;

    if (argc > 2 && strcmp(argv[1], "-o") == 0) {
        outdir = argv[2];
        argi = 3;
    }
    nfiles = argc - argi;
    if (nfiles < 2 || nfiles > 64) {
        fprintf(stderr, "usage: %s [-o DIR] <sip-file> <sip-file> [...]\n",
          argv[0]);
        return (2);
    }
    for (int i = 0; i < nfiles; i++) {
        const char *path = argv[argi + i];
        const char *base = strrchr(path, '/');
        struct stream s = {0};
        char name[512];
        size_t len;

        base = base != NULL ? base + 1 : path;
        bufs[i] = load(path, &len);
        add_record(&s, &peers[i % 2], bufs[i], len);
        fprintf(stderr, "smoke: %s (%zu bytes):\n", base, len);
        run_whole(base, &s, 1);
        snprintf(name, sizeof(name), "%s.stream", base);
        save(outdir, name, &s);
        stream_free(&s);
        add_record(&multi, &peers[i % 2], bufs[i], len);
    }
    fprintf(stderr, "smoke: multi.stream (%zu records, %zu bytes, one TM):\n",
      multi.nrecs, multi.len);
    run_whole("multi.stream", &multi, 1);
#ifdef FUZZ_SIP_RECV_REGISTRAR
    fprintf(stderr, "smoke: registrar: %zu REGISTERs, %zu answered 200, "
      "%zu messages built\n", fuzz_sip_recv_last.nregister,
      fuzz_sip_recv_last.nregister_ok, fuzz_sip_recv_last.nsent);
    if (fuzz_sip_recv_last.nregister_ok == 0 ||
      fuzz_sip_recv_last.nsent < fuzz_sip_recv_last.nregister)
        die("multi.stream: no REGISTER answered 200, or not all answered");
    {
        struct stream later = {0};

        /* The first file again, an hour on: its bindings reaped first */
        for (size_t i = 0; i < multi.nrecs; i++)
            add_record(&later, multi.recs[i].peer, multi.recs[i].payload,
              multi.recs[i].len);
        add_record(&later, &later_peer, multi.recs[0].payload,
          multi.recs[0].len);
        run_whole("later.stream", &later, 0);
        save(outdir, "later.stream", &later);
        stream_free(&later);
    }
    {
        struct stream replace = {0};

        /* The files again, handled with replace */
        for (size_t i = 0; i < multi.nrecs; i++)
            add_record(&replace, &replace_peers[i % 2], multi.recs[i].payload,
              multi.recs[i].len);
        run_whole("replace.stream", &replace, 0);
        if (fuzz_sip_recv_last.nregister_ok == 0)
            die("replace.stream: no REGISTER answered 200");
        save(outdir, "replace.stream", &replace);
        stream_free(&replace);
    }
#endif
    save(outdir, "multi.stream", &multi);
    run_prefixes("multi.stream", &multi);
    run_limits();
    stream_free(&multi);
    for (int i = 0; i < nfiles; i++)
        free(bufs[i]);
    fprintf(stderr, "smoke: all OK\n");
    return (0);
}
