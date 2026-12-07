#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "usipy_debug.h"
#include "usipy_port/log.h"
#include "public/usipy_str.h"
#include "public/usipy_msg_heap.h"
#include "public/usipy_sip_msg.h"
#include "public/usipy_sip_hdr_types.h"
#include "public/usipy_sip_method_types.h"
#include "public/usipy_sip_register.h"
#include "usipy_sip_hdr.h"
#include "usipy_sip_hdr_cseq.h"
#include "usipy_sip_hdr_db.h"
#include "usipy_sip_hdr_nameaddr.h"
#include "usipy_sip_method_db.h"
#include "usipy_sip_msg_priv.h"
#include "usipy_sip_uri.h"

struct usipy_sip_register_expires_hdr {
    bool present;
    unsigned int expires;
};

/*
 * The scratch a response's header is parsed into, not to change the
 * response: a Contact of a URI and some 25 parameters, of its own and
 * its URI's, between them
 */
#define USIPY_SIP_REGISTER_RES_SCRATCH 1024

struct usipy_sip_register_contacts {
    bool wildcard;
    struct usipy_sip_register_expires_hdr hdr;
    size_t ncontacts;
    struct usipy_sip_register_contact *contacts;
};

/*
 * delta-seconds (RFC 3261 25.1): one digit or more, a value over 2^32-1
 * taken for 2^32-1 (20.19).
 */
static int
usipy_sip_register_delta_seconds(const struct usipy_str *sp, unsigned int *resp)
{
    uint64_t r = 0;

    if (sp->l == 0)
        return (-1);
    for (size_t i = 0; i < sp->l; i++) {
        const char c = sp->s.ro[i];

        if (c < '0' || c > '9')
            return (-1);
        if (r <= UINT32_MAX)
            r = r * 10 + (uint64_t)(c - '0');
    }
    *resp = (r > UINT32_MAX) ? UINT32_MAX : (unsigned int)r;
    return (0);
}

/*
 * qvalue (RFC 3261 25.1): "0" [ "." 0*3DIGIT ] / "1" [ "." 0*3("0") ], in
 * thousandths.
 */
static int
usipy_sip_register_qvalue(const struct usipy_str *sp, unsigned int *resp)
{
    unsigned int r, scale = 100;

    if (sp->l == 0 || (sp->s.ro[0] != '0' && sp->s.ro[0] != '1'))
        return (-1);
    r = (unsigned int)(sp->s.ro[0] - '0') * 1000;
    if (sp->l == 1) {
        *resp = r;
        return (0);
    }
    if (sp->s.ro[1] != '.' || sp->l > 5)
        return (-1);
    for (size_t i = 2; i < sp->l; i++, scale /= 10) {
        const char c = sp->s.ro[i];

        if (c < '0' || c > '9')
            return (-1);
        r += (unsigned int)(c - '0') * scale;
    }
    if (r > 1000)
        return (-1);
    *resp = r;
    return (0);
}

static int
usipy_sip_register_expires_val(const struct usipy_str *vp,
  struct usipy_sip_register_expires_hdr *ehp)
{

    if (usipy_sip_register_delta_seconds(vp, &ehp->expires) != 0)
        return (USIPY_SIP_REGISTER_ERR_EXPIRES);
    ehp->present = true;
    return (USIPY_SIP_REGISTER_OK);
}

/* The Expires header of a request, if it has one, parsed in the request */
static int
usipy_sip_register_parse_expires_hdr(struct usipy_msg *mp,
  struct usipy_sip_register_expires_hdr *ehp)
{
    const struct usipy_sip_hdr *shp;

    *ehp = (struct usipy_sip_register_expires_hdr){0};
    if (!USIPY_MSG_HDR_PRESENT(mp, USIPY_HF_EXPIRES))
        return (USIPY_SIP_REGISTER_OK);
    if (usipy_sip_msg_parse_hdrs(mp, USIPY_HFT_MASK(USIPY_HF_EXPIRES), 1) != 0)
        return (USIPY_SIP_REGISTER_ERR_EXPIRES);
    shp = usipy_sip_msg_first_hdr(mp, USIPY_HF_EXPIRES);
    USIPY_DASSERT(shp != NULL && shp->parsed.generic != NULL);
    return (usipy_sip_register_expires_val(shp->parsed.generic, ehp));
}

/*
 * The Expires header of a response, if it has one, parsed into hp if the
 * response hasn't: the response is not changed.
 */
static int
usipy_sip_register_res_expires_hdr(const struct usipy_msg *mp,
  struct usipy_msg_heap *hp, struct usipy_sip_register_expires_hdr *ehp)
{
    const struct usipy_sip_hdr *shp;
    union usipy_sip_hdr_parsed parsed;

    *ehp = (struct usipy_sip_register_expires_hdr){0};
    shp = usipy_sip_msg_first_hdr(mp, USIPY_HF_EXPIRES);
    if (shp == NULL)
        return (USIPY_SIP_REGISTER_OK);
    if (usipy_sip_msg_hdr_parse_ro(mp, shp, hp, &parsed) != 0)
        return (USIPY_SIP_REGISTER_ERR_EXPIRES);
    return (usipy_sip_register_expires_val(parsed.generic, ehp));
}

/*
 * A Contact (not "*"): its URI, parsed into hp, its expires (its
 * parameter's, else the Expires header's, else dflt_expires) and its q.
 */
static int
usipy_sip_register_parse_contact(struct usipy_msg_heap *hp,
  const struct usipy_sip_hdr_nameaddr *nap,
  const struct usipy_sip_register_expires_hdr *ehp, unsigned int dflt_expires,
  struct usipy_sip_register_contact *cp)
{
    const struct usipy_str *pvp;

    *cp = (struct usipy_sip_register_contact){.nameaddr = nap};
    cp->uri = usipy_sip_uri_parse(hp, &cp->nameaddr->addr_spec);
    if (cp->uri == NULL)
        return (USIPY_SIP_REGISTER_ERR_CONTACT);
    pvp = usipy_sip_hdr_nameaddr_get_param(cp->nameaddr, "expires");
    if (pvp != NULL) {
        if (usipy_sip_register_delta_seconds(pvp, &cp->expires) != 0)
            return (USIPY_SIP_REGISTER_ERR_CONTACT);
        cp->expires_src = USIPY_SIP_REGISTER_EXPIRES_PARAM;
    } else if (ehp->present) {
        cp->expires = ehp->expires;
        cp->expires_src = USIPY_SIP_REGISTER_EXPIRES_HEADER;
    } else {
        cp->expires = dflt_expires;
        cp->expires_src = USIPY_SIP_REGISTER_EXPIRES_DEFAULT;
    }
    pvp = usipy_sip_hdr_nameaddr_get_param(cp->nameaddr, "q");
    if (pvp != NULL) {
        if (usipy_sip_register_qvalue(pvp, &cp->q.milli) != 0)
            return (USIPY_SIP_REGISTER_ERR_CONTACT);
        cp->q.has = true;
    }
    return (USIPY_SIP_REGISTER_OK);
}

static bool
usipy_sip_register_is_wildcard(const struct usipy_sip_hdr *shp)
{
    const struct usipy_str wildcard = USIPY_2STR("*");

    return (usipy_str_eq(&shp->onwire.value, &wildcard));
}

/*
 * The Contacts of a REGISTER, each of them to be good. A Contact of "*"
 * is the wildcard, not one of them.
 */
static int
usipy_sip_register_parse_contacts(struct usipy_msg *mp, unsigned int dflt_expires,
  struct usipy_sip_register_contacts *rcp)
{
    size_t nhdrs = 0;
    int rval;

    *rcp = (struct usipy_sip_register_contacts){0};
    rval = usipy_sip_register_parse_expires_hdr(mp, &rcp->hdr);
    if (rval != USIPY_SIP_REGISTER_OK)
        return (rval);
    if (!USIPY_MSG_HDR_PRESENT(mp, USIPY_HF_CONTACT))
        return (USIPY_SIP_REGISTER_OK);
    if (usipy_sip_msg_parse_hdrs(mp, USIPY_HFT_MASK(USIPY_HF_CONTACT), 0) != 0)
        return (USIPY_SIP_REGISTER_ERR_CONTACT);
    for (unsigned int i = 0; i < mp->nhdrs; i++) {
        if (mp->hdrs[i].hf_type->cantype == USIPY_HF_CONTACT)
            nhdrs++;
    }
    rcp->contacts = usipy_msg_heap_alloc(&mp->heap,
      sizeof(rcp->contacts[0]) * nhdrs);
    if (rcp->contacts == NULL)
        return (USIPY_SIP_REGISTER_ERR_NOSPC);
    for (unsigned int i = 0; i < mp->nhdrs; i++) {
        const struct usipy_sip_hdr *shp = &mp->hdrs[i];

        if (shp->hf_type->cantype != USIPY_HF_CONTACT)
            continue;
        if (usipy_sip_register_is_wildcard(shp)) {
            rcp->wildcard = true;
            continue;
        }
        rval = usipy_sip_register_parse_contact(&mp->heap, shp->parsed.contact,
          &rcp->hdr, dflt_expires, &rcp->contacts[rcp->ncontacts]);
        if (rval != USIPY_SIP_REGISTER_OK)
            return (rval);
        rcp->ncontacts++;
    }
    return (USIPY_SIP_REGISTER_OK);
}

int
usipy_sip_register_req_parse(struct usipy_msg *mp, unsigned int dflt_expires,
  struct usipy_sip_register_req *rp)
{
    struct usipy_sip_register_contacts rc;
    const struct usipy_sip_hdr *shp;
    int rval;

    USIPY_DASSERT(mp != NULL);
    USIPY_DASSERT(rp != NULL);

    *rp = (struct usipy_sip_register_req){0};
    if (mp->kind != USIPY_SIP_MSG_REQ ||
      mp->sline.parsed.rl.method->cantype != USIPY_SIP_METHOD_REGISTER)
        return (USIPY_SIP_REGISTER_ERR_METHOD);
    if (usipy_sip_msg_get_to_uri(mp, &rp->to_uri) != 0 ||
      usipy_sip_msg_get_from_uri(mp, &rp->from_uri) != 0)
        return (USIPY_SIP_REGISTER_ERR_HDRS);
    if (usipy_sip_msg_parse_hdrs(mp, USIPY_HFT_MASK(USIPY_HF_CALLID) |
      USIPY_HFT_MASK(USIPY_HF_CSEQ), 1) != 0)
        return (USIPY_SIP_REGISTER_ERR_HDRS);
    shp = usipy_sip_msg_first_hdr(mp, USIPY_HF_CALLID);
    USIPY_DASSERT(shp != NULL && shp->parsed.generic != NULL);
    rp->call_id = *shp->parsed.generic;
    shp = usipy_sip_msg_first_hdr(mp, USIPY_HF_CSEQ);
    USIPY_DASSERT(shp != NULL && shp->parsed.cseq != NULL);
    rp->cseq = shp->parsed.cseq->val;
    rval = usipy_sip_register_parse_contacts(mp, dflt_expires, &rc);
    if (rval != USIPY_SIP_REGISTER_OK)
        return (rval);
    if (rc.wildcard && (rc.ncontacts != 0 || !rc.hdr.present ||
      rc.hdr.expires != 0))
        return (USIPY_SIP_REGISTER_ERR_WILDCARD);
    rp->wildcard = rc.wildcard;
    rp->ncontacts = rc.ncontacts;
    rp->contacts = rc.contacts;
    return (USIPY_SIP_REGISTER_OK);
}


int
usipy_sip_register_res_expires(const struct usipy_msg *mp, const struct usipy_str *user,
  unsigned int *expiresp)
{
    char scratch[USIPY_SIP_REGISTER_RES_SCRATCH];
    struct usipy_msg_heap heap;
    struct usipy_sip_register_expires_hdr eh;
    struct usipy_sip_register_contact c;
    unsigned int first_expires = 0;
    bool has_first_c = false;

    USIPY_DASSERT(mp != NULL);
    USIPY_DASSERT(user != NULL);
    USIPY_DASSERT(expiresp != NULL);

    if (!USIPY_MSG_HDR_PRESENT(mp, USIPY_HF_CONTACT))
        return (-1);
    /*
     * An Expires the UA can't make out is the response's, -1: not taken
     * for absent. The registrar's Contacts of the other bindings of the
     * address of record are its own business: one the UA can't make out
     * is not one to take the UA's expires from, and is skipped.
     */
    usipy_msg_heap_init(&heap, scratch, sizeof(scratch), NULL, 0);
    if (usipy_sip_register_res_expires_hdr(mp, &heap, &eh) != USIPY_SIP_REGISTER_OK)
        return (-1);
    for (unsigned int i = 0; i < mp->nhdrs; i++) {
        const struct usipy_sip_hdr *shp = &mp->hdrs[i];
        union usipy_sip_hdr_parsed parsed;

        if (shp->hf_type->cantype != USIPY_HF_CONTACT ||
          usipy_sip_register_is_wildcard(shp))
            continue;
        /* Each Contact parsed into the scratch, none kept past its turn */
        usipy_msg_heap_init(&heap, scratch, sizeof(scratch), NULL, 0);
        if (usipy_sip_msg_hdr_parse_ro(mp, shp, &heap, &parsed) != 0 ||
          usipy_sip_register_parse_contact(&heap, parsed.contact, &eh, 0, &c) !=
          USIPY_SIP_REGISTER_OK) {
            /* Bad, or too big for the scratch (no binding of the UA's lost unsaid) */
            USIPY_LOGD("usipy_sip_register", "a Contact of the response skipped: "
              "unparsable, or over the %u-byte scratch (%lu bytes of it left)",
              (unsigned int)sizeof(scratch),
              (unsigned long)usipy_msg_heap_remaining(&heap));
            continue;
        }
        if (c.expires_src != USIPY_SIP_REGISTER_EXPIRES_PARAM)
            continue;
        if (user->l == 0 || usipy_str_eq(&c.uri->user, user)) {
            *expiresp = c.expires;
            return (0);
        }
        if (!has_first_c) {
            first_expires = c.expires;
            has_first_c = true;
        }
    }
    if (eh.present) {
        *expiresp = eh.expires;
        return (0);
    }
    if (!has_first_c)
        return (-1);
    *expiresp = first_expires;
    return (0);
}
