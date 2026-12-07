/*
 * Shared definitions for the SIP receive-path fuzz harness
 * (fuzz_sip_recv.c) and its fixed-input smoke driver
 * (fuzz_sip_recv_smoke.c). See fuzz/README.md for the input format.
 */
#ifndef USIPY_FUZZ_SIP_RECV_H
#define USIPY_FUZZ_SIP_RECV_H

#include <stddef.h>
#include <stdint.h>

#include "public/microsippy.h"

/* Record body: flags, peer address (4 or 16 bytes), peer port, payload. */
#define FUZZ_SIP_REC_F_IPV6    0x01	/* flags bit 0: peer is IPv6 */
/* flags bit 1, registrar build only: an hour after the record before */
#define FUZZ_SIP_REC_F_LATER   0x02
/* flags bit 2, registrar build only: the record's handled with replace */
#define FUZZ_SIP_REC_F_REPLACE 0x04
#define FUZZ_SIP_REC_HDR_V4    (1 + 4 + 2)
#define FUZZ_SIP_REC_HDR_V6    (1 + 16 + 2)
/* Largest payload dispatched: the POSIX CLIs' receive buffer size. */
#define FUZZ_SIP_MAX_PAYLOAD   2048

/* One length-prefixed record, as returned by fuzz_sip_get_chunk(). */
struct fuzz_sip_chunk {
    size_t size;
    const uint8_t *data;
    size_t rem_size;
    const uint8_t *rem_data;
};

struct fuzz_sip_chunk fuzz_sip_get_chunk(const uint8_t *, size_t);

/*
 * Optional observer, NULL in the libFuzzer build. The smoke driver sets
 * it to check every dispatched record: the exact handle_incoming input
 * (TM, peer, payload) and its result.
 */
struct fuzz_sip_dispatch {
    size_t index;		/* record number within this input */
    size_t offset;		/* offset of the record's payload in the input */
    const struct usipy_sip_tm_handle_incoming_in *hin;
    const struct usipy_sip_tm_handle_incoming_out *hout;
    int rval;
};
extern void (*fuzz_sip_recv_observe)(const struct fuzz_sip_dispatch *);

/* Per-input totals of the last LLVMFuzzerTestOneInput() call. */
struct fuzz_sip_recv_stats {
    size_t ndispatched;
    size_t consumed;		/* input bytes framed into records */
#ifdef FUZZ_SIP_RECV_REGISTRAR
    size_t nregister;		/* REGISTERs the registrar had */
    size_t nregister_ok;	/* of them answered 200 */
    size_t nsent;		/* messages the TM built to send */
#endif
};
extern struct fuzz_sip_recv_stats fuzz_sip_recv_last;

int LLVMFuzzerTestOneInput(const uint8_t *, size_t);

#endif
