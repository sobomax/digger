#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "public/usipy_sip_tm_sockaddr.h"
#include "usipy_tm_uac_cli.h"

int
usipy_tm_uac_cli_parse_u32(const char *arg, uint32_t minv, uint32_t maxv,
  uint32_t *outp)
{
    char *endp;
    unsigned long v;

    if (arg == NULL || outp == NULL) {
        return (-1);
    }
    errno = 0;
    v = strtoul(arg, &endp, 10);
    if (errno != 0 || endp == arg || *endp != '\0' || v < minv || v > maxv) {
        return (-1);
    }
    *outp = (uint32_t)v;
    return (0);
}

int
usipy_tm_uac_cli_parse_target(const char *ip, uint16_t port,
  struct sockaddr_storage *ss, socklen_t *slenp,
  struct usipy_sip_tm_addr *targetp)
{
    struct usipy_sip_tm_addr target = {
      .af = AF_INET,
      .port = port,
      .transport = USIPY_SIP_TM_TRANSPORT_UDP,
      .host = {.s.ro = ip, .l = strlen(ip)},
    };

    if (usipy_sip_tm_addr_to_sockaddr(&target, ss, slenp) != 0) {
        target.af = AF_INET6;
        if (usipy_sip_tm_addr_to_sockaddr(&target, ss, slenp) != 0) {
            return (-1);
        }
    }
    *targetp = target;
    return (0);
}

int
usipy_tm_uac_cli_format_uri_host(char *buf, size_t len,
  const struct usipy_sip_tm_addr *targetp)
{
    int blen;

    if (targetp->af == AF_INET) {
        blen = snprintf(buf, len, "%.*s", USIPY_SFMT(&targetp->host));
        return ((blen < 0 || (size_t)blen >= len) ? -1 : blen);
    }
#ifdef AF_INET6
    if (targetp->af == AF_INET6) {
        blen = snprintf(buf, len, "[%.*s]", USIPY_SFMT(&targetp->host));
        return ((blen < 0 || (size_t)blen >= len) ? -1 : blen);
    }
#endif
    return (-1);
}
