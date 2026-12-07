#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "usipy_str.h"

struct usipy_msg;
struct usipy_sip_hdr_nameaddr;
struct usipy_sip_uri;

/*
 * The Contacts of a REGISTER, or of its response, and their expiry
 * (RFC 3261 10.2, 10.3). All of it is in the message's heap, as its parsed
 * headers are, and lives as long as the message.
 */

/* Where a Contact's expires came from */
enum usipy_sip_register_expires_src {
    USIPY_SIP_REGISTER_EXPIRES_PARAM = 0,   /* its expires parameter */
    USIPY_SIP_REGISTER_EXPIRES_HEADER,      /* the Expires header */
    USIPY_SIP_REGISTER_EXPIRES_DEFAULT      /* neither: the caller's default */
};

/* A Contact's q, or none */
struct usipy_sip_register_q {
    bool has;
    unsigned int milli;                     /* 0..1000 */
};

struct usipy_sip_register_contact {
    const struct usipy_sip_hdr_nameaddr *nameaddr;
    const struct usipy_sip_uri *uri;
    unsigned int expires;                   /* s, 2^32-1 at most */
    enum usipy_sip_register_expires_src expires_src;
    struct usipy_sip_register_q q;
};

struct usipy_sip_register_req {
    const struct usipy_sip_uri *to_uri;     /* the address of record (10.3 step 5) */
    const struct usipy_sip_uri *from_uri;
    struct usipy_str call_id;
    uint32_t cseq;
    bool wildcard;                          /* Contact: *, and Expires: 0 */
    size_t ncontacts;                       /* none and no wildcard: a query */
    const struct usipy_sip_register_contact *contacts;
};

enum usipy_sip_register_err {
    USIPY_SIP_REGISTER_OK = 0,
    USIPY_SIP_REGISTER_ERR_NOSPC = -1,      /* the message's heap is full */
    USIPY_SIP_REGISTER_ERR_METHOD = -2,     /* not a REGISTER request */
    USIPY_SIP_REGISTER_ERR_HDRS = -3,       /* a To, From, Call-ID or CSeq missing or bad */
    USIPY_SIP_REGISTER_ERR_CONTACT = -4,    /* a Contact not of a URI, or its expires or q bad */
    USIPY_SIP_REGISTER_ERR_EXPIRES = -5,    /* an Expires not delta-seconds */
    USIPY_SIP_REGISTER_ERR_WILDCARD = -6    /* a Contact: * with others, or not with Expires: 0 */
};

/*
 * A REGISTER request: its address of record, its Contacts, each of its
 * expires parameter, else of the Expires header, else of dflt_expires.
 * USIPY_SIP_REGISTER_OK or an error.
 */
int usipy_sip_register_req_parse(struct usipy_msg *, unsigned int dflt_expires,
  struct usipy_sip_register_req *);

/*
 * The expires a registrar's 2xx grants a UA's Contact: that of the user's
 * first Contact with an expires parameter (any user's, if user is empty),
 * else that of the Expires header, else that of the first Contact with an
 * expires parameter. The response is left as it is: its headers are
 * parsed into a scratch of the call's own, unless it has them parsed. A
 * Contact the UA can't make out is not taken; an Expires it can't is the
 * response's, -1. 0, or -1 if the response has none, or no Contact.
 */
int usipy_sip_register_res_expires(const struct usipy_msg *, const struct usipy_str *user,
  unsigned int *expiresp);
