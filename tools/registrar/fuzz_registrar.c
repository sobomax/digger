/* Digger Reloaded
   Copyright (c) Maksym Sobolyev <sobomax@sippysoft.com> */

/*
 * libFuzzer harness for the NetSim local registrar: netsim_sip in local
 * registrar mode (no server_host), the game's own code, fed what its
 * socket would receive.
 *
 * One input is a stream of received UDP packets, cut into records with the
 * length-prefix framing of rtpproxy's fuzz helper rfz_get_chunk(), as
 * microsippy's fuzz/fuzz_sip_recv.c has it; each record holds one packet:
 * flags, the peer address and port it came from, then the packet bytes.
 * See README.md for the byte layout.
 *
 * For each input the harness creates one netsim_sip and, for each record,
 * in order: moves the virtual clock (rt_clock.c) on by the record's time
 * step, hands the packet to netsim_sip_handle_packet() if
 * netsim_sip_packet_looks_like() (as netsim.c does with what its socket
 * gets), calls netsim_sip_run() (expiry reaping, the transactions' timers
 * and their sends) and takes all of its events. Then it destroys the
 * netsim_sip.
 *
 * No packet is sent or received: netsim_socket_sendto() is linked to
 * rt_fuzz_net.c's, which keeps what would be sent for the smoke driver,
 * and netsim_sockaddr_resolve_udp() to one that takes IPv4 addresses only
 * (no DNS). netsim_sip_create() takes a socket, which the TM gets its
 * local address from (getsockname(2)) and netsim_sip sends on: one AF_INET
 * datagram socket, created once per process and never bound, connected,
 * read or written.
 *
 * This file is compiled into fuzz_registrar, linked with the fuzzing
 * engine (libFuzzer provides main()), and into fuzz_registrar_smoke, with
 * fuzz_registrar_smoke.c, which feeds it the scenarios' streams only.
 */

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

#include "fuzz_registrar.h"
#include "rt_clock.h"
#include "rt_scenario.h"

/* digger_log.c's: the log goes nowhere, see fuzz_reg_init() */
FILE *digger_log;

void (*fuzz_reg_observe)(const struct fuzz_reg_dispatch *);
struct fuzz_reg_stats fuzz_reg_last;

const uint64_t fuzz_reg_steps_ms[FUZZ_REG_F_STEP_MASK + 1] = {
  0, 1, 10, 100, 1000, 2000, 32000, 64000,
  270000, 300000, 600000, 3600000, 86400000ULL, 604800000ULL,
  1ULL << 32, 1ULL << 40,
};

/* The clock is not to go past this (some 557 years after it starts):
   a record that would take it there ends the stream */
#define FUZZ_REG_MAX_NOW_MS (1ULL << 44)

/*
 * rfz_get_chunk()'s framing: the record's length minus one is the sum of
 * the leading length bytes, every 255 of them meaning another length byte
 * follows. A record running past the end of the input is cut to the bytes
 * that remain.
 */
struct fuzz_reg_chunk
fuzz_reg_get_chunk(const uint8_t *data, size_t size)
{
  struct fuzz_reg_chunk chunk = {0};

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

static netsim_socket_t
fuzz_reg_sock(void)
{
  static netsim_socket_t sock = NETSIM_SOCKET_INVALID;
  int fd;

  if (sock == NETSIM_SOCKET_INVALID) {
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
      perror("socket");
      abort();
    }
    sock = (netsim_socket_t)fd;
  }
  return (sock);
}

static void
fuzz_reg_init(void)
{

  if (digger_log != NULL)
    return;
  digger_log = fopen("/dev/null", "w");
  if (digger_log == NULL) {
    perror("/dev/null");
    abort();
  }
}

/* A record body's peer, its header's length; 0 if it's too short */
static size_t
fuzz_reg_decode_peer(const uint8_t *p, size_t len, netsim_sockaddr_t *peerp)
{
  const bool v6 = (p[0] & FUZZ_REG_F_IPV6) != 0;
  const size_t alen = v6 ? 16 : 4;
  const size_t hlen = v6 ? FUZZ_REG_REC_HDR_V6 : FUZZ_REG_REC_HDR_V4;
  uint16_t port;

  if (len < hlen)
    return (0);
  port = (uint16_t)((p[1 + alen] << 8) | p[2 + alen]);
  memset(peerp, '\0', sizeof(*peerp));
  if (v6) {
    struct sockaddr_in6 *sin6 = (struct sockaddr_in6 *)&peerp->ss;

    sin6->sin6_family = AF_INET6;
    memcpy(&sin6->sin6_addr, p + 1, 16);
    sin6->sin6_port = htons(port);
    peerp->len = sizeof(*sin6);
  } else {
    struct sockaddr_in *sin = (struct sockaddr_in *)&peerp->ss;

    sin->sin_family = AF_INET;
    memcpy(&sin->sin_addr, p + 1, 4);
    sin->sin_port = htons(port);
    peerp->len = sizeof(*sin);
  }
  return (hlen);
}

static struct netsim_sip *
fuzz_reg_create(bool expect_peer)
{
  struct netsim_sip_config cfg;
  struct netsim_sip *sp;
  char errbuf[NETSIM_SIP_ERR_BUFSIZE], port[NETSIM_SIP_PORT_BUFSIZE];

  memset(&cfg, '\0', sizeof(cfg));
  netsim_sip_config_rebind(&cfg);
  strcpy(cfg.username_buf, "registrar");
  cfg.username.l = strlen(cfg.username_buf);
  if (expect_peer) {
    strcpy(cfg.peer_user_buf, RT_EXPECTED_PEER);
    cfg.peer_user.l = strlen(cfg.peer_user_buf);
  }
  snprintf(port, sizeof(port), "%u", (unsigned int)FUZZ_REG_LOCAL_PORT);
  sp = netsim_sip_create(&cfg, fuzz_reg_sock(), FUZZ_REG_LOCAL_HOST, port,
    errbuf, sizeof(errbuf));
  if (sp == NULL) {
    fprintf(stderr, "netsim_sip_create: %s\n", errbuf);
    abort();
  }
  return (sp);
}

int
LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  struct fuzz_reg_chunk chunk = {.rem_size = size, .rem_data = data};
  struct netsim_sip *sp;
  netsim_sockaddr_t local;
  struct sockaddr_in *lsin;
  size_t index;

  memset(&fuzz_reg_last, '\0', sizeof(fuzz_reg_last));
  if (size == 0)
    return (0);
  fuzz_reg_init();
  rt_clock_reset();
  memset(&local, '\0', sizeof(local));
  lsin = (struct sockaddr_in *)&local.ss;
  lsin->sin_family = AF_INET;
  lsin->sin_port = htons(FUZZ_REG_LOCAL_PORT);
  if (inet_pton(AF_INET, FUZZ_REG_LOCAL_HOST, &lsin->sin_addr) != 1)
    abort();
  local.len = sizeof(*lsin);
  sp = NULL;
  index = 0;
  do {
    struct netsim_sip_event events[FUZZ_REG_MAX_EVENTS];
    struct fuzz_reg_dispatch d;
    netsim_sockaddr_t peer;
    uint64_t step_ms;
    size_t hlen, plen, nevents;
    char *pkt;

    chunk = fuzz_reg_get_chunk(chunk.rem_data, chunk.rem_size);
    if (chunk.size == 0)
      break;
    hlen = fuzz_reg_decode_peer(chunk.data, chunk.size, &peer);
    if (hlen == 0)
      break;
    plen = chunk.size - hlen;
    if (plen > FUZZ_REG_MAX_PAYLOAD)
      break;
    step_ms = fuzz_reg_steps_ms[(chunk.data[0] >> FUZZ_REG_F_STEP_SHIFT) &
      FUZZ_REG_F_STEP_MASK];
    if (rt_clock_ms() + step_ms > FUZZ_REG_MAX_NOW_MS)
      break;
    if (sp == NULL) {
      fuzz_reg_last.expect_peer =
        (chunk.data[0] & FUZZ_REG_F_EXPECT_PEER) != 0;
      sp = fuzz_reg_create(fuzz_reg_last.expect_peer);
    }
    fuzz_reg_net_reset(fuzz_reg_sock());
    rt_clock_advance_ms(step_ms);
    /* Exact-size copy, so the sanitizer sees reads past the packet */
    pkt = NULL;
    if (plen > 0) {
      pkt = malloc(plen);
      if (pkt == NULL)
        abort();
      memcpy(pkt, chunk.data + hlen, plen);
    }
    memset(&d, '\0', sizeof(d));
    d.now_ms = rt_clock_ms();
    d.handed = pkt != NULL && netsim_sip_packet_looks_like(pkt, plen);
    if (d.handed)
      d.handled = netsim_sip_handle_packet(sp, pkt, plen, &peer, &local);
    d.run = netsim_sip_run(sp);
    for (nevents = 0; nevents < FUZZ_REG_MAX_EVENTS &&
         netsim_sip_pop_event(sp, &events[nevents]); nevents++)
      continue;
    fuzz_reg_last.ndispatched++;
    fuzz_reg_last.consumed = size - chunk.rem_size;
    if (fuzz_reg_observe != NULL) {
      d.index = index;
      d.offset = (size_t)(chunk.data + hlen - data);
      d.peer = &peer;
      d.len = plen;
      d.nevents = nevents;
      d.events = events;
      d.sp = sp;
      fuzz_reg_observe(&d);
    }
    free(pkt);
    index++;
  } while (chunk.rem_size > 1);
  netsim_sip_destroy(sp);
  return (0);
}
