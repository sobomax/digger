/* Digger Reloaded
   Copyright (c) Maksym Sobolyev <sobomax@sippysoft.com> */

/*
 * Shared definitions of the NetSim registrar fuzz harness
 * (fuzz_registrar.c), its sends (rt_fuzz_net.c) and its fixed-input smoke
 * driver (fuzz_registrar_smoke.c). See README.md for the input format.
 */
#ifndef FUZZ_REGISTRAR_H
#define FUZZ_REGISTRAR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "netsim_sip.h"

/* Record body: flags, peer address (4 or 16 bytes), peer port, payload */
#define FUZZ_REG_F_IPV6        0x01  /* the peer is IPv6 */
#define FUZZ_REG_F_STEP_SHIFT  1     /* bits 1-4: the time step, see below */
#define FUZZ_REG_F_STEP_MASK   0x0f
/* The first record's: the registrar's expected peer_user is
   RT_EXPECTED_PEER (rather than none, any user taken) */
#define FUZZ_REG_F_EXPECT_PEER 0x20
#define FUZZ_REG_REC_HDR_V4    (1 + 4 + 2)
#define FUZZ_REG_REC_HDR_V6    (1 + 16 + 2)
/* The largest payload taken: netsim_rx.c's receive buffer (NETSIM_RX_BUFSIZE) */
#define FUZZ_REG_MAX_PAYLOAD   4096
/* What the registrar's socket is, as netsim_sip has it */
#define FUZZ_REG_LOCAL_HOST    "127.0.0.1"
#define FUZZ_REG_LOCAL_PORT    5060

/* The virtual time (ms) each record moves the clock on by before its
   packet, by its time step (flags bits 1-4) */
extern const uint64_t fuzz_reg_steps_ms[FUZZ_REG_F_STEP_MASK + 1];

/* One length-prefixed record, as rtpproxy's rfz_get_chunk() has it */
struct fuzz_reg_chunk {
  size_t size;
  const uint8_t *data;
  size_t rem_size;
  const uint8_t *rem_data;
};

struct fuzz_reg_chunk fuzz_reg_get_chunk(const uint8_t *data, size_t size);

/* A packet netsim_sip sent (netsim_socket_sendto(), see rt_fuzz_net.c) */
#define FUZZ_REG_MAX_SENT 16
struct fuzz_reg_sent {
  netsim_sockaddr_t to;
  size_t len;
  char buf[FUZZ_REG_MAX_PAYLOAD];
};

/* The harness's socket: the only one netsim_sip is to send on; what it
   sends from now on kept (up to FUZZ_REG_MAX_SENT of them), none sent */
void fuzz_reg_net_reset(netsim_socket_t sock);
size_t fuzz_reg_net_nsent(void);
/* All of them, including those not kept */
size_t fuzz_reg_net_nsent_all(void);
const struct fuzz_reg_sent *fuzz_reg_net_sent(size_t i);

/*
 * Optional observer, NULL in the libFuzzer build. The smoke driver sets it
 * to check every record: what netsim_sip was handed, what it sent, its
 * events and the registrar's bindings after it.
 */
#define FUZZ_REG_MAX_EVENTS 16
struct fuzz_reg_dispatch {
  size_t index;          /* the record's, in this input */
  size_t offset;         /* of its payload in the input */
  uint64_t now_ms;       /* the virtual time it was handed in at */
  const netsim_sockaddr_t *peer;
  size_t len;            /* its payload's */
  bool handed;           /* netsim_sip_handle_packet() called with it */
  bool handled;          /* and its result */
  bool run;              /* netsim_sip_run()'s result after it */
  size_t nevents;
  const struct netsim_sip_event *events;
  struct netsim_sip *sp;
};
extern void (*fuzz_reg_observe)(const struct fuzz_reg_dispatch *);

/* Per-input totals of the last LLVMFuzzerTestOneInput() call */
struct fuzz_reg_stats {
  size_t ndispatched;
  size_t consumed;       /* input bytes framed into records */
  bool expect_peer;
};
extern struct fuzz_reg_stats fuzz_reg_last;

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

#endif
