/* Digger Reloaded
   Copyright (c) Maksym Sobolyev <sobomax@sippysoft.com> */

/*
 * The NetSim local registrar (netsim_sip in local registrar mode, the
 * game's own code) on a loopback UDP socket of an ephemeral port, and
 * REGISTERs sent to it from loopback sockets of the test's: the scenarios
 * of rt_scenario.c, one registrar each, then one with a NetSim SIP client
 * (netsim_sip in client mode, microsippy's REGISTER UAC) registering with
 * it, refreshing its binding and leaving it to expire.
 *
 * As the game has it (netsim.c): a packet is handed to
 * netsim_sip_handle_packet() if netsim_sip_packet_looks_like(), then
 * netsim_sip_run() is called and its events taken. Time is the tools'
 * virtual clock (rt_clock.c), moved by the scenarios only; no socket is
 * ever waited on for longer than RT_WAIT_MS, nothing is ever retried.
 *
 * Usage: registrar_test [-v] [scenario ...]
 *   -v  netsim_sip's log and the messages, to stderr
 * Exit status 0 if every step is PASS, XFAIL or LIMIT; 1 otherwise.
 */

#include "netsim_sip_internal.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "rt_clock.h"
#include "rt_scenario.h"

/* digger_log.c's: stderr when NULL */
FILE *digger_log;

#define RT_WAIT_MS 1000
#define RT_REGISTRAR_USER "registrar"
#define RT_CLIENT_USER "bob"

struct rt_registrar {
  netsim_socket_t sock;
  netsim_sockaddr_t local;
  char port[NETSIM_SIP_PORT_BUFSIZE];
  struct netsim_sip *sp;
  int peers[RT_PEERS];
};

static bool verbose;

static void
die(const char *what)
{

  fprintf(stderr, "registrar_test: %s: %s\n", what, strerror(errno));
  exit(2);
}

static bool
wait_readable(int fd, int timeout_ms)
{
  struct pollfd pfd = {.fd = fd, .events = POLLIN};
  int rval;

  rval = poll(&pfd, 1, timeout_ms);
  if (rval < 0)
    die("poll");
  return (rval == 1);
}

static void
config_init(struct netsim_sip_config *cfgp, const char *user,
  const char *server_port, const char *peer_user)
{

  memset(cfgp, '\0', sizeof(*cfgp));
  netsim_sip_config_rebind(cfgp);
  strcpy(cfgp->username_buf, user);
  cfgp->username.l = strlen(user);
  if (server_port != NULL) {
    strcpy(cfgp->password_buf, "secret");
    cfgp->password.l = strlen(cfgp->password_buf);
    strcpy(cfgp->server_host_buf, RT_REGISTRAR_HOST);
    cfgp->server_host.l = strlen(cfgp->server_host_buf);
    strcpy(cfgp->server_port_buf, server_port);
    cfgp->server_port.l = strlen(server_port);
  }
  if (peer_user != NULL) {
    strcpy(cfgp->peer_user_buf, peer_user);
    cfgp->peer_user.l = strlen(peer_user);
  }
}

/* A socket bound to the loopback address and a port of the system's */
static bool
open_sip_socket(netsim_socket_t *sockp, netsim_sockaddr_t *addrp,
  char *port, size_t portlen)
{
  char desc[64], errbuf[NETSIM_SIP_ERR_BUFSIZE];

  if (!netsim_socket_open_bound_udp(RT_REGISTRAR_HOST, "0", sockp, desc,
        sizeof(desc), errbuf, sizeof(errbuf))) {
    fprintf(stderr, "registrar_test: socket: %s\n", errbuf);
    return (false);
  }
  if (!netsim_socket_getsockname(*sockp, addrp)) {
    netsim_socket_close(*sockp);
    return (false);
  }
  snprintf(port, portlen, "%u", (unsigned int)ntohs(
    ((const struct sockaddr_in *)&addrp->ss)->sin_port));
  return (true);
}

static bool
registrar_open(struct rt_registrar *rp, const char *peer_user)
{
  struct netsim_sip_config cfg;
  struct sockaddr_in sin;
  char errbuf[NETSIM_SIP_ERR_BUFSIZE];
  size_t i;

  memset(rp, '\0', sizeof(*rp));
  if (!open_sip_socket(&rp->sock, &rp->local, rp->port, sizeof(rp->port)))
    return (false);
  config_init(&cfg, RT_REGISTRAR_USER, NULL, peer_user);
  rp->sp = netsim_sip_create(&cfg, rp->sock, RT_REGISTRAR_HOST, rp->port,
    errbuf, sizeof(errbuf));
  if (rp->sp == NULL) {
    fprintf(stderr, "registrar_test: netsim_sip_create: %s\n", errbuf);
    netsim_socket_close(rp->sock);
    return (false);
  }
  for (i = 0; i < RT_PEERS; i++) {
    rp->peers[i] = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (rp->peers[i] < 0)
      die("socket");
    memset(&sin, '\0', sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(rp->peers[i], (struct sockaddr *)&sin, sizeof(sin)) != 0)
      die("bind");
  }
  return (true);
}

static void
registrar_close(struct rt_registrar *rp)
{
  size_t i;

  netsim_sip_destroy(rp->sp);
  netsim_socket_close(rp->sock);
  for (i = 0; i < RT_PEERS; i++)
    close(rp->peers[i]);
}

/* What came to the registrar's socket, as netsim.c hands it on; how many
   packets it took */
static unsigned int
registrar_receive(struct netsim_sip *sp, netsim_socket_t sock,
  const netsim_sockaddr_t *localp, int timeout_ms)
{
  char buf[RT_MSG_BUFSIZE];
  netsim_sockaddr_t peer;
  unsigned int n;
  int len;

  for (n = 0; wait_readable((int)sock, n == 0 ? timeout_ms : 0); n++) {
    len = netsim_socket_recvfrom(sock, buf, sizeof(buf), &peer);
    if (len < 0)
      die("recvfrom");
    if (verbose)
      fprintf(stderr, "registrar_test: registrar got %d bytes:\n%.*s\n", len,
        len, buf);
    if (netsim_sip_packet_looks_like(buf, (size_t)len))
      (void)netsim_sip_handle_packet(sp, buf, (size_t)len, &peer, localp);
  }
  return (n);
}

static void
drain_events(struct netsim_sip *sp, struct rt_observed *obsp)
{
  struct netsim_sip_event ev;

  while (netsim_sip_pop_event(sp, &ev))
    rt_observe_event(obsp, &ev);
}

static void
collect_responses(struct rt_registrar *rp, unsigned int nexp,
  struct rt_observed *obsp)
{
  char buf[RT_MSG_BUFSIZE];
  ssize_t len;
  unsigned int i, ngot;

  /* Loopback datagrams are there once sent; the wait's only for those
     expected and not there yet, for as long as RT_WAIT_MS at most */
  for (ngot = 0;; ngot++) {
    struct pollfd pfds[RT_PEERS];

    for (i = 0; i < RT_PEERS; i++)
      pfds[i] = (struct pollfd){.fd = rp->peers[i], .events = POLLIN};
    if (poll(pfds, RT_PEERS, ngot < nexp ? RT_WAIT_MS : 0) <= 0)
      break;
    for (i = 0; i < RT_PEERS; i++) {
      if ((pfds[i].revents & POLLIN) == 0)
        continue;
      len = recv(rp->peers[i], buf, sizeof(buf), MSG_DONTWAIT);
      if (len < 0)
        die("recv");
      if (verbose)
        fprintf(stderr, "registrar_test: peer %u got:\n%.*s\n", i, (int)len,
          buf);
      rt_observe_response(obsp, buf, (size_t)len, i);
      break;
    }
  }
}

static bool
run_scenario(const struct rt_scenario *scp, struct rt_totals *totp)
{
  struct rt_registrar reg;
  const struct sockaddr_in *sinp;
  char msg[RT_MSG_BUFSIZE], why[256];
  size_t stepi, len;
  unsigned int rep, nexp;

  rt_clock_reset();
  if (!registrar_open(&reg, scp->expect_alice ? RT_EXPECTED_PEER : NULL))
    return (false);
  sinp = (const struct sockaddr_in *)&reg.local.ss;
  for (stepi = 0; stepi < scp->nsteps; stepi++) {
    const struct rt_step *stp = &scp->steps[stepi];

    for (rep = 1; rep <= rt_step_repeats(stp); rep++) {
      struct rt_observed obs;
      enum rt_verdict v;
      bool matched;

      memset(&obs, '\0', sizeof(obs));
      rt_clock_advance_ms(stp->advance_ms);
      len = rt_step_render(scp, stepi, rep, msg, sizeof(msg));
      if (len != 0) {
        if (sendto(reg.peers[stp->peer], msg, len, 0,
              (const struct sockaddr *)sinp, sizeof(*sinp)) != (ssize_t)len)
          die("sendto");
        if (registrar_receive(reg.sp, reg.sock, &reg.local, RT_WAIT_MS) != 1) {
          fprintf(stderr, "registrar_test: the REGISTER never came\n");
          registrar_close(&reg);
          return (false);
        }
      }
      if (!netsim_sip_run(reg.sp)) {
        snprintf(why, sizeof(why), "netsim_sip_run() failed");
        matched = false;
      } else {
        drain_events(reg.sp, &obs);
        for (nexp = 0; nexp < RT_MAX_RESP && stp->status[nexp] != 0; nexp++)
          continue;
        collect_responses(&reg, nexp, &obs);
        matched = rt_step_check(stp, rep, &obs, reg.sp, rt_clock_ms(), why,
          sizeof(why));
      }
      v = rt_step_verdict(stp, matched);
      rt_report(totp, scp->name, stepi, rep, stp, v, why);
    }
  }
  registrar_close(&reg);
  return (true);
}

/*
 * A NetSim SIP client (the game's, microsippy's REGISTER UAC in it)
 * registering with the registrar, both of them here, the packets going
 * between their sockets: registered, refreshed on its own once the time
 * comes, gone and left to expire.
 */
struct rt_client {
  netsim_socket_t sock;
  netsim_sockaddr_t local;
  char port[NETSIM_SIP_PORT_BUFSIZE];
  struct netsim_sip *sp;
};

/* Both sides' turns, till nothing more goes between them */
static void
pump(struct rt_registrar *rp, struct rt_client *cp, struct rt_observed *robsp,
  struct rt_observed *cobsp)
{
  unsigned int i, moved;

  for (i = 0; i < 8; i++) {
    if (!netsim_sip_run(cp->sp) || !netsim_sip_run(rp->sp))
      robsp->nevents_other++;
    moved = registrar_receive(rp->sp, rp->sock, &rp->local, 0);
    if (!netsim_sip_run(rp->sp))
      robsp->nevents_other++;
    moved += registrar_receive(cp->sp, cp->sock, &cp->local, 0);
    drain_events(rp->sp, robsp);
    drain_events(cp->sp, cobsp);
    if (moved == 0)
      break;
  }
}

static bool
client_check(const struct rt_step *stp, const struct rt_observed *robsp,
  const struct rt_observed *cobsp, const struct rt_registrar *rp,
  bool client_registered, char *why, size_t whylen)
{

  if (!rt_step_check(stp, 1, robsp, rp->sp, rt_clock_ms(), why, whylen))
    return (false);
  if (cobsp->nevents_other != 0) {
    snprintf(why, whylen, "client: %u events other than REGISTERED",
      cobsp->nevents_other);
    return (false);
  }
  if (!client_registered) {
    snprintf(why, whylen, "client: not registered");
    return (false);
  }
  return (true);
}

static bool
run_client_scenario(struct rt_totals *totp)
{
  struct rt_registrar reg;
  struct rt_client cl;
  struct netsim_sip_config cfg;
  char errbuf[NETSIM_SIP_ERR_BUFSIZE], why[256];
  char bound_contact[RT_HDR_BUFSIZE];
  uint16_t bound_port;
  size_t stepi;

  rt_clock_reset();
  if (!registrar_open(&reg, NULL))
    return (false);
  memset(&cl, '\0', sizeof(cl));
  if (!open_sip_socket(&cl.sock, &cl.local, cl.port, sizeof(cl.port))) {
    registrar_close(&reg);
    return (false);
  }
  /* Its Contact: its socket's address */
  snprintf(bound_contact, sizeof(bound_contact), "sip:%s@%s:%s",
    RT_CLIENT_USER, RT_REGISTRAR_HOST, cl.port);
  bound_port = (uint16_t)atoi(cl.port);
  const struct rt_step steps[] = {
    {
      .what = "the NetSim client registers (300 s)",
      .user = RT_CLIENT_USER,
      .nregistered = 1,
      .binding = RT_BINDING_SET,
      .bound_contact = bound_contact,
      .bound_port = bound_port,
      .remaining_ms = 300000,
      .nbound = RT_SOME(1),
    },
    {
      .what = "270 s on, the client refreshes it on its own",
      .advance_ms = 270000,
      .user = RT_CLIENT_USER,
      .nregistered = 1,
      .binding = RT_BINDING_SET,
      .bound_contact = bound_contact,
      .bound_port = bound_port,
      .remaining_ms = 300000,
      .nbound = RT_SOME(1),
    },
    {
      .what = "the client gone, 300 s on: its binding reaped",
      .advance_ms = 300000,
      .user = RT_CLIENT_USER,
      .binding = RT_BINDING_NONE,
      .nbound = RT_SOME(0),
    },
  };
  config_init(&cfg, RT_CLIENT_USER, reg.port, NULL);
  cl.sp = netsim_sip_create(&cfg, cl.sock, RT_REGISTRAR_HOST, cl.port, errbuf,
    sizeof(errbuf));
  if (cl.sp == NULL) {
    fprintf(stderr, "registrar_test: client netsim_sip_create: %s\n", errbuf);
    netsim_socket_close(cl.sock);
    registrar_close(&reg);
    return (false);
  }
  for (stepi = 0; stepi < sizeof(steps) / sizeof(steps[0]); stepi++) {
    const struct rt_step *stp = &steps[stepi];
    struct rt_observed robs, cobs;
    bool matched;

    memset(&robs, '\0', sizeof(robs));
    memset(&cobs, '\0', sizeof(cobs));
    rt_clock_advance_ms(stp->advance_ms);
    if (stp->binding == RT_BINDING_NONE) {
      if (cl.sp != NULL) {
        netsim_sip_destroy(cl.sp);
        cl.sp = NULL;
      }
      if (!netsim_sip_run(reg.sp))
        robs.nevents_other++;
      drain_events(reg.sp, &robs);
      matched = rt_step_check(stp, 1, &robs, reg.sp, rt_clock_ms(), why,
        sizeof(why));
    } else {
      pump(&reg, &cl, &robs, &cobs);
      /* The client's REGISTERED isn't one of netsim_sip's events, only
         netsim_sip_registration_ready() */
      matched = client_check(stp, &robs, &cobs, &reg,
        netsim_sip_registration_ready(cl.sp), why, sizeof(why));
    }
    rt_report(totp, "client", stepi, 1, stp, rt_step_verdict(stp, matched), why);
  }
  netsim_socket_close(cl.sock);
  registrar_close(&reg);
  return (true);
}

int
main(int argc, char **argv)
{
  struct rt_totals tot;
  size_t i;
  int argi, nrun;
  bool ok;

  /* What's been done so far, should a sanitizer end it */
  setvbuf(stdout, NULL, _IOLBF, 0);
  memset(&tot, '\0', sizeof(tot));
  argi = 1;
  if (argi < argc && strcmp(argv[argi], "-v") == 0) {
    verbose = true;
    argi++;
  }
  if (!verbose) {
    digger_log = fopen("/dev/null", "w");
    if (digger_log == NULL)
      die("/dev/null");
  }
  ok = true;
  nrun = 0;
  for (i = 0; i < rt_nscenarios; i++) {
    int j;

    for (j = argi; j < argc && strcmp(argv[j], rt_scenarios[i].name) != 0;
         j++)
      continue;
    if (argi < argc && j == argc)
      continue;
    nrun++;
    ok = run_scenario(&rt_scenarios[i], &tot) && ok;
  }
  {
    int j;

    for (j = argi; j < argc && strcmp(argv[j], "client") != 0; j++)
      continue;
    if (argi == argc || j < argc) {
      nrun++;
      ok = run_client_scenario(&tot) && ok;
    }
  }
  if (nrun == 0) {
    fprintf(stderr, "registrar_test: no such scenario\n");
    return (2);
  }
  return (rt_totals_report("registrar_test", &tot, ok) ? 0 : 1);
}
