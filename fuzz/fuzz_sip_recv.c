/*
 * libFuzzer harness for the usipy (microsippy) SIP receive path.
 *
 * One input is a stream of received UDP packets. It is cut into records
 * with the length-prefix framing of rtpproxy's fuzz helper rfz_get_chunk()
 * (scripts/fuzz/rfz_chunk.c), and each record holds one packet: the peer
 * address and port it came from, then the packet bytes. See fuzz/README.md
 * for the byte layout.
 *
 * For each input the harness creates one transaction manager (TM),
 * passes every record, in order and synchronously, to
 * usipy_sip_tm_handle_incoming() on that TM, then destroys the TM.
 * usipy_sip_tm_handle_incoming() is the first function the POSIX CLIs
 * (ua_cli, usipy_register_cli) call on a packet after recv(2); the CLIs
 * are not changed. The packet bytes are passed unchanged and are never
 * generated or interpreted by the harness.
 *
 * No packet is sent or received: there is no socket I/O and
 * usipy_sip_tm_run(), the only TM function that transmits, is never
 * called. usipy_sip_tm_ctor() takes its local address from an AF_INET or
 * AF_INET6 socket with getsockname(2) and does nothing else with it, so the
 * TM is given one AF_INET datagram socket, created once per process and
 * never bound, connected, read or written (local address 0.0.0.0:0).
 *
 * This file is compiled twice:
 *   - into usipy_fuzz_sip_recv, linked with the fuzzing engine (libFuzzer
 *     provides main(); OSS-Fuzz ships it as fuzz_sip_recv)
 *   - into usipy_fuzz_sip_recv_smoke, alongside fuzz_sip_recv_smoke.c,
 *     which feeds fixed local files only.
 *
 * With FUZZ_SIP_RECV_REGISTRAR defined (usipy_fuzz_sip_registrar and its
 * smoke driver) the TM has a registrar (usipy_sip_registrar.h) answering
 * the REGISTERs, with a table of its own for each input. Every REGISTER's
 * answer is checked against the table: an error leaves it as it was, a
 * 200 leaves it consistent. After each record the TM is run, its
 * responses built and handed to a callback that sends nothing, and its
 * terminated transactions reaped. A record with FUZZ_SIP_REC_F_LATER in
 * its flags arrives an hour after the one before it, so that bindings
 * expire and are reaped; one with FUZZ_SIP_REC_F_REPLACE is handled by
 * the registrar with replace, its 200 checked to leave the bindings of
 * its address of record those of its own Contacts.
 */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>

#include "fuzz_sip_recv.h"

#ifdef FUZZ_SIP_RECV_REGISTRAR
#include "public/usipy_sip_registrar.h"
#include "public/usipy_sip_tm_utils.h"
#include "usipy_sip_method_db.h"
#endif

void (*fuzz_sip_recv_observe)(const struct fuzz_sip_dispatch *);
struct fuzz_sip_recv_stats fuzz_sip_recv_last;

#ifdef FUZZ_SIP_RECV_REGISTRAR
/* Fewer than two addresses of record's worth, so that the table fills */
#define FUZZ_REGISTRAR_NBINDINGS 12
#define FUZZ_REGISTRAR_NTX       4
#define FUZZ_REGISTRAR_LATER_MS  (3601 * 1000)

#define FUZZ_REQUIRE(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "%s:%d: registrar check failed: %s\n", __FILE__, \
          __LINE__, #cond); \
        abort(); \
    } \
} while (0)

struct fuzz_registrar {
    struct usipy_sip_registrar reg;
    struct usipy_sip_registrar_callbacks cbs;
    struct usipy_sip_registrar_binding bindings[FUZZ_REGISTRAR_NBINDINGS];
    struct usipy_sip_registrar_binding before[FUZZ_REGISTRAR_NBINDINGS];
    size_t nchanged;
    size_t nbound;
    struct usipy_sip_registrar_binding last_bound;
};

static void
fuzz_registrar_changed(void *arg, const struct usipy_sip_registrar_binding *bp)
{
    struct fuzz_registrar *frp = arg;

    FUZZ_REQUIRE(bp >= frp->bindings &&
      bp < frp->bindings + FUZZ_REGISTRAR_NBINDINGS && bp->valid);
    frp->nchanged++;
}

static void
fuzz_registrar_bound(void *arg, const struct usipy_sip_registrar_binding *bp)
{
    struct fuzz_registrar *frp = arg;

    fuzz_registrar_changed(arg, bp);
    frp->nbound++;
    frp->last_bound = *bp;
}

/*
 * The table after a 200 of replace that bound a Contact: the bindings of
 * its address of record are its own, of its Call-ID and CSeq
 */
static void
fuzz_registrar_check_replaced(const struct fuzz_registrar *frp)
{
    const struct usipy_sip_registrar_binding *lbp = &frp->last_bound;

    for (size_t i = 0; i < FUZZ_REGISTRAR_NBINDINGS; i++) {
        const struct usipy_sip_registrar_binding *bp = &frp->bindings[i];

        if (!bp->valid || bp->aor_len != lbp->aor_len ||
          memcmp(bp->aor, lbp->aor, lbp->aor_len) != 0)
            continue;
        FUZZ_REQUIRE(bp->cseq == lbp->cseq && bp->call_id_len == lbp->call_id_len &&
          memcmp(bp->call_id, lbp->call_id, lbp->call_id_len) == 0);
    }
}

/* The table after a 200: each binding live, of a bound size, and once */
static void
fuzz_registrar_check_table(const struct fuzz_registrar *frp, uint64_t now_ms)
{

    for (size_t i = 0; i < FUZZ_REGISTRAR_NBINDINGS; i++) {
        const struct usipy_sip_registrar_binding *bp = &frp->bindings[i];
        const struct usipy_str aor = {.s.ro = bp->aor, .l = bp->aor_len};
        const struct usipy_sip_registrar_binding *obp;
        struct usipy_sip_tm_addr target;
        size_t naor = 0;

        if (!bp->valid)
            continue;
        FUZZ_REQUIRE(bp->expires_at_ms > now_ms);
        FUZZ_REQUIRE(bp->aor_len > 0 && bp->aor_len <= sizeof(bp->aor));
        FUZZ_REQUIRE(bp->contact_len > 0 && bp->contact_len <= sizeof(bp->contact));
        /* A name has no host (it isn't resolved), an address its own bytes */
        if (bp->target.af == AF_UNSPEC) {
            FUZZ_REQUIRE(bp->target.host_len == 0);
            FUZZ_REQUIRE(usipy_sip_registrar_binding_target(bp, &target) == -1);
        } else {
            FUZZ_REQUIRE(bp->target.host_len > 0 &&
              bp->target.host_len < sizeof(bp->target.host));
            FUZZ_REQUIRE(usipy_sip_registrar_binding_target(bp, &target) == 0);
            FUZZ_REQUIRE(target.host.s.ro == bp->target.host &&
              target.host.l == bp->target.host_len);
        }
        for (obp = usipy_sip_registrar_find(&frp->reg, &aor, NULL); obp != NULL;
          obp = usipy_sip_registrar_find(&frp->reg, &aor, obp)) {
            naor++;
            FUZZ_REQUIRE(obp == bp || obp->contact_len != bp->contact_len ||
              memcmp(obp->contact, bp->contact, bp->contact_len) != 0);
        }
        FUZZ_REQUIRE(naor <= USIPY_SIP_REGISTRAR_AOR_BINDINGS);
    }
}

static void
fuzz_registrar_request(void *arg, const struct usipy_sip_tm_handle_incoming_in *hin,
  const struct usipy_msg *msg)
{
    struct fuzz_registrar *frp = arg;
    const struct usipy_sip_tm_tx *txp;
    size_t tx_index;
    int rval;

    if (msg->sline.parsed.rl.method->cantype != USIPY_SIP_METHOD_REGISTER)
        return;
    fuzz_sip_recv_last.nregister++;
    /* What the handler reaps first, so that the rest is its REGISTER's */
    usipy_sip_registrar_reap(&frp->reg, hin->now_ms);
    memcpy(frp->before, frp->bindings, sizeof(frp->before));
    frp->nchanged = 0;
    frp->nbound = 0;
    rval = usipy_sip_registrar_handle(&frp->reg, hin->tm, hin, msg,
      &tx_index);
    txp = usipy_sip_tm_get_transaction(hin->tm, tx_index);
    if (rval == USIPY_SIP_TM_OK) {
        FUZZ_REQUIRE(txp != NULL && txp->role == USIPY_SIP_TM_ROLE_UAS);
        FUZZ_REQUIRE(txp->role_data.uas.last_status_code >= 200);
    }
    if (rval != USIPY_SIP_TM_OK || txp->role_data.uas.last_status_code != 200) {
        /* Not stored: the table as it was */
        FUZZ_REQUIRE(frp->nchanged == 0);
        FUZZ_REQUIRE(memcmp(frp->before, frp->bindings, sizeof(frp->before)) == 0);
        return;
    }
    fuzz_sip_recv_last.nregister_ok++;
    fuzz_registrar_check_table(frp, hin->now_ms);
    if (frp->reg.replace && frp->nbound != 0)
        fuzz_registrar_check_replaced(frp);
}

static int
fuzz_registrar_send_to(void *arg, size_t tx_index, const struct usipy_sip_tm_tx *txp,
  const struct usipy_sip_tm_outbound *outp)
{

    (void)arg;
    (void)tx_index;
    (void)txp;
    FUZZ_REQUIRE(outp->raw.l > 0);
    fuzz_sip_recv_last.nsent++;
    return (0);
}
#endif

/*
 * Same framing as rfz_get_chunk(): the record length minus one is the sum
 * of the leading length bytes, where every 255 byte means "another length
 * byte follows". A record running past the end of the input is cut to
 * the bytes that remain.
 */
struct fuzz_sip_chunk
fuzz_sip_get_chunk(const uint8_t *data, size_t size)
{
    struct fuzz_sip_chunk chunk = {0};

    while (chunk.size < size) {
        size -= 1;
        chunk.size += data[0];
        data += 1;
        if (data[-1] != 255)
            break;
    }
    chunk.size += 1;
    if (chunk.size > size)
        chunk.size = size;
    chunk.data = data;
    chunk.rem_size = size - chunk.size;
    chunk.rem_data = data + chunk.size;
    return (chunk);
}

static int
fuzz_tm_sock(void)
{
    static int sock = -1;

    if (sock < 0) {
        sock = socket(AF_INET, SOCK_DGRAM, 0);
        if (sock < 0) {
            perror("socket");
            abort();
        }
    }
    return (sock);
}

/* Decode a record body's source metadata; returns the header length or 0. */
static size_t
fuzz_decode_peer(const uint8_t *p, size_t len, struct usipy_sip_tm_addr *peer,
  char *host, size_t hostlen)
{
    const int v6 = (p[0] & FUZZ_SIP_REC_F_IPV6) != 0;
    const size_t alen = v6 ? 16 : 4;
    const size_t hlen = v6 ? FUZZ_SIP_REC_HDR_V6 : FUZZ_SIP_REC_HDR_V4;

    if (len < hlen)
        return (0);
    if (inet_ntop(v6 ? AF_INET6 : AF_INET, p + 1, host, hostlen) == NULL) {
        perror("inet_ntop");
        abort();
    }
    peer->af = v6 ? AF_INET6 : AF_INET;
    peer->port = (uint16_t)((p[1 + alen] << 8) | p[2 + alen]);
    peer->transport = USIPY_SIP_TM_TRANSPORT_UDP;
    peer->host = (struct usipy_str){.s.ro = host, .l = strlen(host)};
    return (hlen);
}

int
LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static const struct usipy_sip_tm_timer_policy timers;
    static const struct usipy_sip_tm_addr local = {
        .af = AF_INET,
        .port = 0,
        .transport = USIPY_SIP_TM_TRANSPORT_UDP,
        .host = {.s.ro = "0.0.0.0", .l = 7},
    };
    static const char empty[1];
#ifdef FUZZ_SIP_RECV_REGISTRAR
    static struct fuzz_registrar fr;
    const struct usipy_sip_tm_callbacks tm_cbs = {
        .arg = &fr,
        .incoming_request = fuzz_registrar_request,
    };
    const struct usipy_sip_tm_ctor_params tm_ctorp = {
        .sock = fuzz_tm_sock(),
        .transport = USIPY_SIP_TM_TRANSPORT_UDP,
        .max_transactions = FUZZ_REGISTRAR_NTX,
        .callbacks = &tm_cbs,
    };
#else
    const struct usipy_sip_tm_ctor_params tm_ctorp = {
        .sock = fuzz_tm_sock(),
        .transport = USIPY_SIP_TM_TRANSPORT_UDP,
        .max_transactions = 2,
    };
#endif
    struct fuzz_sip_chunk chunk = {.rem_size = size, .rem_data = data};
    struct usipy_sip_tm *tm;
    uint64_t now_ms = 1000;
    size_t index = 0;

    memset(&fuzz_sip_recv_last, '\0', sizeof(fuzz_sip_recv_last));
    if (size == 0)
        return (0);
#ifdef FUZZ_SIP_RECV_REGISTRAR
    memset(&fr, '\0', sizeof(fr));
    fr.cbs = (struct usipy_sip_registrar_callbacks){.arg = &fr,
      .bound = fuzz_registrar_bound, .unbound = fuzz_registrar_changed};
    fr.reg = (struct usipy_sip_registrar){.bindings = fr.bindings,
      .nbindings = FUZZ_REGISTRAR_NBINDINGS, .max_expires = 7200,
      .min_expires = 60, .callbacks = &fr.cbs};
#endif
    tm = usipy_sip_tm_ctor(&tm_ctorp);
    if (tm == NULL) {
        fprintf(stderr, "usipy_sip_tm_ctor failed\n");
        abort();
    }
    do {
        char host[INET6_ADDRSTRLEN];
        struct usipy_sip_tm_addr peer;
        struct usipy_sip_tm_handle_incoming_in hin;
        struct usipy_sip_tm_handle_incoming_out hout;
        size_t hlen, plen;
        char *pkt;

        chunk = fuzz_sip_get_chunk(chunk.rem_data, chunk.rem_size);
        if (chunk.size == 0)
            break;
        hlen = fuzz_decode_peer(chunk.data, chunk.size, &peer, host,
          sizeof(host));
        if (hlen == 0)
            break;
        plen = chunk.size - hlen;
        if (plen > FUZZ_SIP_MAX_PAYLOAD)
            break;
        /* Exact-size copy, so the sanitizer sees reads past the packet. */
        pkt = NULL;
        if (plen > 0) {
            pkt = malloc(plen);
            if (pkt == NULL)
                abort();
            memcpy(pkt, chunk.data + hlen, plen);
        }

#ifdef FUZZ_SIP_RECV_REGISTRAR
        if ((chunk.data[0] & FUZZ_SIP_REC_F_LATER) != 0)
            now_ms += FUZZ_REGISTRAR_LATER_MS;
        fr.reg.replace = (chunk.data[0] & FUZZ_SIP_REC_F_REPLACE) != 0;
#endif
        memset(&hin, '\0', sizeof(hin));
        hin.now_ms = now_ms++;
        hin.tm = tm;
        hin.timers = &timers;
        hin.peer = &peer;
        hin.local = &local;
        hin.buf = pkt != NULL ? pkt : empty;
        hin.len = plen;
        const int rval = usipy_sip_tm_handle_incoming(&hin, &hout);

        fuzz_sip_recv_last.ndispatched++;
        fuzz_sip_recv_last.consumed = size - chunk.rem_size;
        if (fuzz_sip_recv_observe != NULL) {
            const struct fuzz_sip_dispatch ev = {
                .index = index,
                .offset = (size_t)(chunk.data + hlen - data),
                .hin = &hin,
                .hout = &hout,
                .rval = rval,
            };

            fuzz_sip_recv_observe(&ev);
        }
#ifdef FUZZ_SIP_RECV_REGISTRAR
        {
            struct usipy_sip_tm_run_in rin = {
                .now_ms = hin.now_ms,
                .tm = tm,
                .send_to = fuzz_registrar_send_to,
            };
            struct usipy_sip_tm_run_out rout;

            usipy_sip_tm_run(&rin, &rout);
            usipy_sip_tm_reap_terminated(tm);
        }
#endif
        free(pkt);
        index++;
    } while (chunk.rem_size > 1);
    usipy_sip_tm_dtor(tm);
    return (0);
}
