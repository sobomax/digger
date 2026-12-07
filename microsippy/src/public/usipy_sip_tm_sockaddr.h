#pragma once

#include <stddef.h>

#include "usipy_port/network.h"

#include "usipy_sip_tm.h"

/*
 * A TM address and the socket address of the same, numeric hosts only, both
 * ways. The host of a usipy_sip_tm_addr is the text of the address, IPv6
 * ones without brackets, as the TM's own.
 */

/* The longest host text, an IPv6 address's and its NUL (INET6_ADDRSTRLEN) */
#define USIPY_SIP_TM_ADDR_HOSTBUF_SIZE 46

/*
 * The address of sap into ap, its host into hostbuf (which ap's host points
 * into, so it is to live as long as ap is used). 0, or -1 and errno.
 */
int usipy_sip_tm_addr_from_sockaddr(const struct sockaddr *sap, socklen_t salen,
  enum usipy_sip_tm_transport transport, char *hostbuf, size_t hostbuf_len,
  struct usipy_sip_tm_addr *ap);
/* The socket address of ap, whose host is to be one of its af. 0, or -1 and errno */
int usipy_sip_tm_addr_to_sockaddr(const struct usipy_sip_tm_addr *ap,
  struct sockaddr_storage *ssp, socklen_t *slenp);
