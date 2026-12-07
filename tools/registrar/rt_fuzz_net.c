/* Digger Reloaded
   Copyright (c) Maksym Sobolyev <sobomax@sippysoft.com> */

/*
 * What the fuzz harness's netsim_sip has of the network (linked with
 * -Wl,--wrap, see GNUmakefile): its sends kept rather than sent, and
 * names never looked up.
 */

#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fuzz_registrar.h"

int __wrap_netsim_socket_sendto(netsim_socket_t sock, const void *buf,
  size_t len, const netsim_sockaddr_t *addrp);
bool __real_netsim_sockaddr_resolve_udp(const char *host, const char *port,
  netsim_sockaddr_t *addrp, char *errbuf, size_t errbuf_len);
bool __wrap_netsim_sockaddr_resolve_udp(const char *host, const char *port,
  netsim_sockaddr_t *addrp, char *errbuf, size_t errbuf_len);

static netsim_socket_t net_sock = NETSIM_SOCKET_INVALID;
static struct fuzz_reg_sent net_sent[FUZZ_REG_MAX_SENT];
static size_t net_nsent;
static size_t net_nsent_all;

void
fuzz_reg_net_reset(netsim_socket_t sock)
{

  net_sock = sock;
  net_nsent = 0;
  net_nsent_all = 0;
}

size_t
fuzz_reg_net_nsent(void)
{

  return (net_nsent);
}

size_t
fuzz_reg_net_nsent_all(void)
{

  return (net_nsent_all);
}

const struct fuzz_reg_sent *
fuzz_reg_net_sent(size_t i)
{

  return (i < net_nsent ? &net_sent[i] : NULL);
}

/* Sent, as far as netsim_sip is to know: kept, the first
   FUZZ_REG_MAX_SENT of them, cut to FUZZ_REG_MAX_PAYLOAD */
int
__wrap_netsim_socket_sendto(netsim_socket_t sock, const void *buf, size_t len,
  const netsim_sockaddr_t *addrp)
{
  struct fuzz_reg_sent *sentp;

  if (sock == NETSIM_SOCKET_INVALID || sock != net_sock) {
    fprintf(stderr, "netsim_socket_sendto() on socket %ld, not the "
      "harness's %ld\n", (long)sock, (long)net_sock);
    abort();
  }
  net_nsent_all++;
  if (net_nsent < FUZZ_REG_MAX_SENT) {
    sentp = &net_sent[net_nsent++];
    sentp->to = *addrp;
    sentp->len = len < sizeof(sentp->buf) ? len : sizeof(sentp->buf);
    memcpy(sentp->buf, buf, sentp->len);
  }
  return ((int)len);
}

/* An IPv4 address (getaddrinfo(3) of it is no lookup), never a name */
bool
__wrap_netsim_sockaddr_resolve_udp(const char *host, const char *port,
  netsim_sockaddr_t *addrp, char *errbuf, size_t errbuf_len)
{
  struct in_addr addr;

  if (host == NULL || inet_pton(AF_INET, host, &addr) != 1) {
    snprintf(errbuf, errbuf_len, "cannot resolve %s: not looked up by the "
      "fuzz harness", host != NULL ? host : "*");
    return (false);
  }
  return (__real_netsim_sockaddr_resolve_udp(host, port, addrp, errbuf,
    errbuf_len));
}
