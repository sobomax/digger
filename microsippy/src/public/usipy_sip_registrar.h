#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "usipy_str.h"
#include "usipy_sip_register.h"
#include "usipy_sip_tm.h"

struct usipy_msg;

/*
 * A registrar (RFC 3261 10.3) over the TM: the bindings of addresses of
 * record (the To's user, of any domain) to Contact URIs, in a table the
 * caller owns, as it does the TM's transactions.
 *
 * A REGISTER is answered store-then-answer: its 200 is built on the
 * request's transaction, the bindings are committed, and only then
 * usipy_sip_tm_run() sends the 200: a send it can't make goes out with
 * the request's retransmission, the cached 200, the table as it is. A
 * REGISTER whose bindings can't be made gets an error response of its
 * own transaction, and the table is left as it was; one of which no UAS
 * transaction can be made is dropped.
 *
 * A binding's Contact is matched by its URI's bytes, as they came, not
 * RFC 19.1.4's URI equivalence; a binding's target is the numeric address
 * of its Contact URI's host, always for UDP, and none if the host is a
 * name, which the registrar doesn't resolve.
 */

#define USIPY_SIP_REGISTRAR_AOR_MAX      64   /* an address of record's bytes */
#define USIPY_SIP_REGISTRAR_URI_MAX      128  /* a Contact URI's */
#define USIPY_SIP_REGISTRAR_CALLID_MAX   128  /* a Call-ID's */
#define USIPY_SIP_REGISTRAR_HOST_MAX     46   /* a numeric host's (INET6_ADDRSTRLEN) */
#define USIPY_SIP_REGISTRAR_AOR_BINDINGS 8    /* the bindings of an address of record, and the Contacts of a REGISTER */
#define USIPY_SIP_REGISTRAR_DFLT_EXPIRES 3600 /* s, with no expires in a REGISTER */

/*
 * The address of a binding's Contact URI's host, in the binding's own
 * bytes: a numeric one, without brackets, of AF_INET or AF_INET6, or
 * AF_UNSPEC and no host (host_len 0) for a name, which the registrar
 * doesn't resolve (the name is left in the binding's contact); its port,
 * 0 if it has none. usipy_sip_registrar_binding_target() makes a TM
 * address of it.
 */
struct usipy_sip_registrar_target {
    int af;
    uint16_t port;
    size_t host_len;
    char host[USIPY_SIP_REGISTRAR_HOST_MAX];
};

struct usipy_sip_registrar_binding {
    bool valid;
    size_t aor_len;
    char aor[USIPY_SIP_REGISTRAR_AOR_MAX];
    size_t contact_len;
    char contact[USIPY_SIP_REGISTRAR_URI_MAX];         /* the URI, as it came */
    size_t call_id_len;
    char call_id[USIPY_SIP_REGISTRAR_CALLID_MAX];
    uint32_t cseq;
    struct usipy_sip_register_q q;
    struct usipy_sip_registrar_target target;
    uint64_t expires_at_ms;
};

struct usipy_sip_registrar_callbacks {
    void *arg;
    /* A binding stored, or refreshed */
    void (*bound)(void *, const struct usipy_sip_registrar_binding *);
    /* A binding removed (expires 0, Contact: *) or expired, just before it is */
    void (*unbound)(void *, const struct usipy_sip_registrar_binding *);
};

struct usipy_sip_registrar {
    struct usipy_sip_registrar_binding *bindings;   /* zeroed by the caller */
    size_t nbindings;
    const struct usipy_str *only_user;  /* the only address of record, NULL: any */
    unsigned int dflt_expires;          /* 0: USIPY_SIP_REGISTRAR_DFLT_EXPIRES */
    unsigned int max_expires;           /* 0: none; longer ones are shortened */
    unsigned int min_expires;           /* 0: none; shorter ones (not 0) are 423'd */
    /* max_expires, if any, is min_expires at least (asserted by _handle()) */
    /*
     * Last REGISTER wins: a REGISTER that binds a Contact (refreshes one,
     * or adds one) of its address of record removes the address of
     * record's other bindings, as an expires of 0 would: one UA's
     * Contacts at a time, the last REGISTER's (an expires of 0 alone, a
     * Contact: *, a query, change no other binding). Each binding it
     * removes is held to the order of its Call-ID's CSeq, as the
     * wildcard's are, but bindings of another Call-ID are not: a late
     * REGISTER of an old UA (say, a refresh of one that moved, of its
     * own Call-ID) removes the newer UA's bindings and takes the
     * address of record back.
     */
    bool replace;
    const struct usipy_sip_registrar_callbacks *callbacks;  /* NULL: none */
};

/*
 * A REGISTER the TM's incoming_request callback has: expired bindings
 * reaped, then its 200, with all of its address of record's bindings
 * (a query: no Contact), built on the request's transaction, its
 * bindings committed, and the 200 left to usipy_sip_tm_run() to send,
 * or 400, 403 (not only_user), 404 (no user), 423 (a Contact's expires
 * under min_expires, with its Min-Expires), 500 (the 200 too big for
 * the transaction). On a UAS transaction of its own, with hin's timers,
 * peer and local address and now_ms, whose index is put in tx_indexp
 * (USIPY_SIP_TM_TX_INDEX_NONE if none could be made). USIPY_SIP_TM_OK
 * if answered, else the TM's error. The request is the callback's, const:
 * only its headers' parse is cached in it, as any of the TM's would be.
 */
int usipy_sip_registrar_handle(struct usipy_sip_registrar *, struct usipy_sip_tm *,
  const struct usipy_sip_tm_handle_incoming_in *, const struct usipy_msg *,
  size_t *tx_indexp);
/* Expired bindings (expires_at_ms <= now_ms) removed; how many */
size_t usipy_sip_registrar_reap(struct usipy_sip_registrar *, uint64_t now_ms);
/* The binding of aor after bp (NULL: the first), NULL if none */
const struct usipy_sip_registrar_binding *usipy_sip_registrar_find(
  const struct usipy_sip_registrar *, const struct usipy_str *aor,
  const struct usipy_sip_registrar_binding *bp);
/*
 * The address to send to a binding's Contact at, its TM address into ap
 * (whose host is into the binding's target, so it is good as long as
 * the binding is where it is, unchanged), port 5060 if it has none, if
 * its host is an address; -1 if a name
 */
int usipy_sip_registrar_binding_target(const struct usipy_sip_registrar_binding *,
  struct usipy_sip_tm_addr *);
