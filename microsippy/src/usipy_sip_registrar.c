#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "usipy_port/network.h"

#include "usipy_debug.h"
#include "public/usipy_str.h"
#include "public/usipy_sip_msg.h"
#include "public/usipy_sip_sline.h"
#include "public/usipy_sip_tm.h"
#include "public/usipy_sip_tm_sockaddr.h"
#include "public/usipy_sip_register.h"
#include "public/usipy_sip_registrar.h"
#include "usipy_sip_hdr_nameaddr.h"
#include "usipy_sip_res.h"
#include "usipy_sip_uri.h"

_Static_assert(USIPY_SIP_REGISTRAR_HOST_MAX == USIPY_SIP_TM_ADDR_HOSTBUF_SIZE,
  "a binding's host is a TM address's");

static const struct usipy_sip_status usipy_sip_registrar_bad_request = {
  .code = 400, .reason_phrase = USIPY_2STR("Bad Request"),
};
static const struct usipy_sip_status usipy_sip_registrar_forbidden = {
  .code = 403, .reason_phrase = USIPY_2STR("Forbidden"),
};
static const struct usipy_sip_status usipy_sip_registrar_not_found = {
  .code = 404, .reason_phrase = USIPY_2STR("Not Found"),
};
static const struct usipy_sip_status usipy_sip_registrar_interval_too_brief = {
  .code = 423, .reason_phrase = USIPY_2STR("Interval Too Brief"),
};
static const struct usipy_sip_status usipy_sip_registrar_server_error = {
  .code = 500, .reason_phrase = USIPY_2STR("Server Internal Error"),
};

/* What a REGISTER's Contact does to its binding */
enum usipy_sip_registrar_op {
    USIPY_SIP_REGISTRAR_OP_NONE = 0,    /* expires 0 and no binding */
    USIPY_SIP_REGISTRAR_OP_ADD,
    USIPY_SIP_REGISTRAR_OP_UPDATE,
    USIPY_SIP_REGISTRAR_OP_REMOVE
};

struct usipy_sip_registrar_change {
    enum usipy_sip_registrar_op op;
    size_t slot;
    struct usipy_sip_registrar_binding binding;     /* for ADD and UPDATE */
};

/*
 * A REGISTER's changes to the table, worked out without making them, and
 * whether they can be made: a status if not. A change of each of its
 * Contacts; with replace, the slots of the other bindings of its address
 * of record, which it removes.
 */
struct usipy_sip_registrar_plan {
    const struct usipy_sip_register_req *req;
    size_t nchanges;
    struct usipy_sip_registrar_change changes[USIPY_SIP_REGISTRAR_AOR_BINDINGS];
    size_t nreplaced;
    size_t replaced[USIPY_SIP_REGISTRAR_AOR_BINDINGS];
};

/* A 200's Contact: "<" URI ">;expires=" 10 digits ";q=" 5 */
#define USIPY_SIP_REGISTRAR_CONTACT_HF_MAX (USIPY_SIP_REGISTRAR_URI_MAX + 32)

struct usipy_sip_registrar_ok_hdrs {
    size_t nhdrs;
    struct usipy_sip_tm_extra_header hdrs[USIPY_SIP_REGISTRAR_AOR_BINDINGS];
    struct usipy_str values[USIPY_SIP_REGISTRAR_AOR_BINDINGS];
    char bufs[USIPY_SIP_REGISTRAR_AOR_BINDINGS][USIPY_SIP_REGISTRAR_CONTACT_HF_MAX];
};

static bool
usipy_sip_registrar_bstr_eq(const char *bs, size_t bl, const struct usipy_str *sp)
{

    return (bl == sp->l && memcmp(bs, sp->s.ro, bl) == 0);
}

static bool
usipy_sip_registrar_binding_of(const struct usipy_sip_registrar_binding *bp,
  const struct usipy_str *aor)
{

    return (bp->valid && usipy_sip_registrar_bstr_eq(bp->aor, bp->aor_len, aor));
}

static void
usipy_sip_registrar_bstr_set(char *bs, size_t *blp, const struct usipy_str *sp)
{

    if (sp->l != 0)
        memcpy(bs, sp->s.ro, sp->l);
    *blp = sp->l;
}

static void
usipy_sip_registrar_unbind(const struct usipy_sip_registrar *rp,
  struct usipy_sip_registrar_binding *bp)
{

    if (rp->callbacks != NULL && rp->callbacks->unbound != NULL)
        rp->callbacks->unbound(rp->callbacks->arg, bp);
    memset(bp, '\0', sizeof(*bp));
}

size_t
usipy_sip_registrar_reap(struct usipy_sip_registrar *rp, uint64_t now_ms)
{
    size_t nreaped = 0;

    USIPY_DASSERT(rp != NULL);

    for (size_t i = 0; i < rp->nbindings; i++) {
        struct usipy_sip_registrar_binding *bp = &rp->bindings[i];

        if (!bp->valid || bp->expires_at_ms > now_ms)
            continue;
        usipy_sip_registrar_unbind(rp, bp);
        nreaped++;
    }
    return (nreaped);
}

const struct usipy_sip_registrar_binding *
usipy_sip_registrar_find(const struct usipy_sip_registrar *rp,
  const struct usipy_str *aor, const struct usipy_sip_registrar_binding *bp)
{
    size_t i;

    USIPY_DASSERT(rp != NULL);
    USIPY_DASSERT(aor != NULL);

    i = (bp == NULL) ? 0 : (size_t)(bp - rp->bindings) + 1;
    for (; i < rp->nbindings; i++) {
        if (usipy_sip_registrar_binding_of(&rp->bindings[i], aor))
            return (&rp->bindings[i]);
    }
    return (NULL);
}

int
usipy_sip_registrar_binding_target(const struct usipy_sip_registrar_binding *bp,
  struct usipy_sip_tm_addr *ap)
{

    USIPY_DASSERT(bp != NULL);
    USIPY_DASSERT(ap != NULL);

    if (bp->target.af == AF_UNSPEC)
        return (-1);
    USIPY_DASSERT(bp->target.host_len > 0 &&
      bp->target.host_len < sizeof(bp->target.host));
    *ap = (struct usipy_sip_tm_addr){.af = bp->target.af,
      .port = (bp->target.port != 0) ? bp->target.port : 5060,
      .transport = USIPY_SIP_TM_TRANSPORT_UDP,
      .host = {.s.ro = bp->target.host, .l = bp->target.host_len}};
    return (0);
}

/*
 * The target of a Contact URI's host: an IPv6 address in brackets, an IPv4
 * one, its bytes copied into the target, or a name (AF_UNSPEC), no host.
 * -1 if in brackets and not an IPv6 address. The target holds no pointer:
 * the binding it is of is copied into the table.
 */
static int
usipy_sip_registrar_set_target(struct usipy_sip_registrar_target *tp,
  const struct usipy_sip_uri *up)
{
    struct usipy_sip_tm_addr addr = {.port = (uint16_t)up->port,
      .transport = USIPY_SIP_TM_TRANSPORT_UDP, .host = up->host};
    struct sockaddr_storage ss;
    socklen_t slen;

    if (addr.host.l >= 2 && addr.host.s.ro[0] == '[') {
        addr.host.s.ro += 1;
        addr.host.l -= 2;
        addr.af = AF_INET6;
        if (usipy_sip_tm_addr_to_sockaddr(&addr, &ss, &slen) != 0)
            return (-1);
    } else {
        addr.af = AF_INET;
        if (usipy_sip_tm_addr_to_sockaddr(&addr, &ss, &slen) != 0)
            addr.af = AF_UNSPEC;
    }
    *tp = (struct usipy_sip_registrar_target){.af = addr.af, .port = addr.port};
    if (addr.af == AF_UNSPEC)
        return (0);   /* a name: the registrar doesn't resolve it */
    USIPY_DASSERT(addr.host.l > 0 && addr.host.l < sizeof(tp->host));
    memcpy(tp->host, addr.host.s.ro, addr.host.l);
    tp->host_len = addr.host.l;
    return (0);
}

/*
 * The expires granted a Contact's requested one, into grantedp: -1 (a 423)
 * if the requested one is under min_expires, held against it before
 * max_expires shortens it (RFC 3261 10.3 step 7); 0 is not under it
 */
static int
usipy_sip_registrar_expires(const struct usipy_sip_registrar *rp,
  unsigned int requested, unsigned int *grantedp)
{

    if (requested != 0 && rp->min_expires != 0 && requested < rp->min_expires)
        return (-1);
    if (rp->max_expires != 0 && requested > rp->max_expires)
        requested = rp->max_expires;
    *grantedp = requested;
    return (0);
}

/*
 * A binding's change by a REGISTER of the same Call-ID is only of a higher
 * CSeq (RFC 3261 10.3 steps 6 and 8).
 */
static bool
usipy_sip_registrar_in_order(const struct usipy_sip_registrar_binding *bp,
  const struct usipy_sip_register_req *reqp)
{

    return (!usipy_sip_registrar_bstr_eq(bp->call_id, bp->call_id_len, &reqp->call_id) ||
      reqp->cseq > bp->cseq);
}

/* A slot of a binding the plan replaces */
static bool
usipy_sip_registrar_plan_replaces(const struct usipy_sip_registrar_plan *pp, size_t slot)
{

    for (size_t i = 0; i < pp->nreplaced; i++) {
        if (pp->replaced[i] == slot)
            return (true);
    }
    return (false);
}

/* A slot of a binding the plan updates, removes or replaces */
static bool
usipy_sip_registrar_plan_changes(const struct usipy_sip_registrar_plan *pp, size_t slot)
{

    for (size_t i = 0; i < pp->nchanges; i++) {
        if ((pp->changes[i].op == USIPY_SIP_REGISTRAR_OP_UPDATE ||
          pp->changes[i].op == USIPY_SIP_REGISTRAR_OP_REMOVE) &&
          pp->changes[i].slot == slot)
            return (true);
    }
    return (usipy_sip_registrar_plan_replaces(pp, slot));
}

/* A slot free, or of a binding the plan removes or replaces */
static bool
usipy_sip_registrar_slot_free(const struct usipy_sip_registrar *rp,
  const struct usipy_sip_registrar_plan *pp, size_t slot)
{

    if (!rp->bindings[slot].valid || usipy_sip_registrar_plan_replaces(pp, slot))
        return (true);
    for (size_t i = 0; i < pp->nchanges; i++) {
        if (pp->changes[i].op == USIPY_SIP_REGISTRAR_OP_REMOVE &&
          pp->changes[i].slot == slot)
            return (true);
    }
    return (false);
}

static const struct usipy_sip_status *
usipy_sip_registrar_plan(const struct usipy_sip_registrar *rp,
  struct usipy_sip_registrar_plan *pp, uint64_t now_ms)
{
    const struct usipy_sip_register_req *reqp = pp->req;
    const struct usipy_str *aor = &reqp->to_uri->user;
    size_t nbound = 0, nadds = 0, nupdates = 0, nremoves = 0, slot = 0;

    for (size_t i = 0; i < rp->nbindings; i++) {
        const struct usipy_sip_registrar_binding *bp = &rp->bindings[i];

        if (!usipy_sip_registrar_binding_of(bp, aor))
            continue;
        if (reqp->wildcard && !usipy_sip_registrar_in_order(bp, reqp))
            return (&usipy_sip_registrar_bad_request);
        nbound++;
    }
    if (reqp->wildcard)
        return (NULL);
    if (reqp->ncontacts > USIPY_SIP_REGISTRAR_AOR_BINDINGS)
        return (&usipy_sip_registrar_server_error);
    for (size_t i = 0; i < reqp->ncontacts; i++) {
        const struct usipy_sip_register_contact *cp = &reqp->contacts[i];
        const struct usipy_str *urip = &cp->nameaddr->addr_spec;
        struct usipy_sip_registrar_change *chp = &pp->changes[pp->nchanges++];
        struct usipy_sip_registrar_binding *nbp = &chp->binding;
        unsigned int expires;

        for (size_t j = 0; j < i; j++) {
            if (usipy_str_eq(&reqp->contacts[j].nameaddr->addr_spec, urip))
                return (&usipy_sip_registrar_bad_request);
        }
        if (usipy_sip_registrar_expires(rp, cp->expires, &expires) != 0)
            return (&usipy_sip_registrar_interval_too_brief);
        chp->op = (expires == 0) ? USIPY_SIP_REGISTRAR_OP_NONE : USIPY_SIP_REGISTRAR_OP_ADD;
        for (size_t j = 0; j < rp->nbindings; j++) {
            const struct usipy_sip_registrar_binding *bp = &rp->bindings[j];

            if (!usipy_sip_registrar_binding_of(bp, aor) ||
              !usipy_sip_registrar_bstr_eq(bp->contact, bp->contact_len, urip))
                continue;
            if (!usipy_sip_registrar_in_order(bp, reqp))
                return (&usipy_sip_registrar_bad_request);
            chp->op = (expires == 0) ? USIPY_SIP_REGISTRAR_OP_REMOVE :
              USIPY_SIP_REGISTRAR_OP_UPDATE;
            chp->slot = j;
            break;
        }
        if (chp->op == USIPY_SIP_REGISTRAR_OP_REMOVE) {
            nremoves++;
            continue;
        }
        if (chp->op == USIPY_SIP_REGISTRAR_OP_NONE)
            continue;
        if (urip->l > sizeof(nbp->contact) || aor->l > sizeof(nbp->aor) ||
          reqp->call_id.l > sizeof(nbp->call_id))
            return (&usipy_sip_registrar_server_error);
        *nbp = (struct usipy_sip_registrar_binding){.valid = true,
          .cseq = reqp->cseq,
          .q = cp->q,
          .expires_at_ms = now_ms + (uint64_t)expires * 1000};
        usipy_sip_registrar_bstr_set(nbp->aor, &nbp->aor_len, aor);
        usipy_sip_registrar_bstr_set(nbp->contact, &nbp->contact_len, urip);
        usipy_sip_registrar_bstr_set(nbp->call_id, &nbp->call_id_len, &reqp->call_id);
        if (usipy_sip_registrar_set_target(&nbp->target, cp->uri) != 0)
            return (&usipy_sip_registrar_bad_request);
        if (chp->op == USIPY_SIP_REGISTRAR_OP_ADD)
            nadds++;
        else
            nupdates++;
    }
    /* The bindings of the address of record its Contacts don't keep */
    if (rp->replace && nadds + nupdates != 0) {
        for (size_t i = 0; i < rp->nbindings; i++) {
            const struct usipy_sip_registrar_binding *bp = &rp->bindings[i];

            if (!usipy_sip_registrar_binding_of(bp, aor) ||
              usipy_sip_registrar_plan_changes(pp, i))
                continue;
            if (!usipy_sip_registrar_in_order(bp, reqp))
                return (&usipy_sip_registrar_bad_request);
            USIPY_DASSERT(pp->nreplaced < USIPY_SIP_REGISTRAR_AOR_BINDINGS);
            pp->replaced[pp->nreplaced++] = i;
            nremoves++;
        }
    }
    if (nbound + nadds - nremoves > USIPY_SIP_REGISTRAR_AOR_BINDINGS)
        return (&usipy_sip_registrar_server_error);
    /* A free slot of its own for each binding added, or one it removes */
    for (size_t i = 0; i < pp->nchanges; i++) {
        struct usipy_sip_registrar_change *chp = &pp->changes[i];

        if (chp->op != USIPY_SIP_REGISTRAR_OP_ADD)
            continue;
        while (slot < rp->nbindings && !usipy_sip_registrar_slot_free(rp, pp, slot))
            slot++;
        if (slot == rp->nbindings)
            return (&usipy_sip_registrar_server_error);
        chp->slot = slot++;
    }
    return (NULL);
}

static int
usipy_sip_registrar_ok_contact(struct usipy_sip_registrar_ok_hdrs *ohp,
  const struct usipy_sip_registrar_binding *bp, uint64_t now_ms)
{
    char *buf = ohp->bufs[ohp->nhdrs];
    const size_t len = sizeof(ohp->bufs[0]);
    const uint64_t expires = (bp->expires_at_ms - now_ms + 999) / 1000;
    int n, qn = 0;

    USIPY_DASSERT(ohp->nhdrs < USIPY_SIP_REGISTRAR_AOR_BINDINGS);
    USIPY_DASSERT(bp->expires_at_ms > now_ms);
    n = snprintf(buf, len, "<%.*s>;expires=%llu", (int)bp->contact_len,
      bp->contact, (unsigned long long)expires);
    if (n < 0 || (size_t)n >= len)
        return (-1);
    if (bp->q.has) {
        qn = snprintf(buf + n, len - (size_t)n, ";q=%u.%03u", bp->q.milli / 1000,
          bp->q.milli % 1000);
        if (qn < 0 || (size_t)qn >= len - (size_t)n)
            return (-1);
    }
    ohp->values[ohp->nhdrs] = (struct usipy_str){.s.ro = buf, .l = (size_t)(n + qn)};
    ohp->hdrs[ohp->nhdrs] = (struct usipy_sip_tm_extra_header){
      .hf_type = USIPY_HF_CONTACT, .value_kind = USIPY_SIP_TM_EH_RAW,
      .value = &ohp->values[ohp->nhdrs]};
    ohp->nhdrs++;
    return (0);
}

/* The Contacts of the 200: the address of record's bindings once the plan's made */
static int
usipy_sip_registrar_ok_contacts(const struct usipy_sip_registrar *rp,
  const struct usipy_sip_registrar_plan *pp, struct usipy_sip_registrar_ok_hdrs *ohp,
  uint64_t now_ms)
{
    const struct usipy_str *aor = &pp->req->to_uri->user;

    ohp->nhdrs = 0;
    if (pp->req->wildcard)
        return (0);
    for (size_t i = 0; i < rp->nbindings; i++) {
        const struct usipy_sip_registrar_binding *bp = &rp->bindings[i];

        if (!usipy_sip_registrar_binding_of(bp, aor) ||
          usipy_sip_registrar_plan_changes(pp, i))
            continue;
        if (usipy_sip_registrar_ok_contact(ohp, bp, now_ms) != 0)
            return (-1);
    }
    for (size_t j = 0; j < pp->nchanges; j++) {
        const struct usipy_sip_registrar_change *chp = &pp->changes[j];

        if (chp->op != USIPY_SIP_REGISTRAR_OP_ADD &&
          chp->op != USIPY_SIP_REGISTRAR_OP_UPDATE)
            continue;
        if (usipy_sip_registrar_ok_contact(ohp, &chp->binding, now_ms) != 0)
            return (-1);
    }
    return (0);
}

static void
usipy_sip_registrar_commit(const struct usipy_sip_registrar *rp,
  const struct usipy_sip_registrar_plan *pp)
{
    const struct usipy_str *aor = &pp->req->to_uri->user;

    if (pp->req->wildcard) {
        for (size_t i = 0; i < rp->nbindings; i++) {
            if (usipy_sip_registrar_binding_of(&rp->bindings[i], aor))
                usipy_sip_registrar_unbind(rp, &rp->bindings[i]);
        }
        return;
    }
    /* The removals first, as an addition can take the slot of one */
    for (size_t j = 0; j < pp->nchanges; j++) {
        const struct usipy_sip_registrar_change *chp = &pp->changes[j];

        if (chp->op == USIPY_SIP_REGISTRAR_OP_REMOVE)
            usipy_sip_registrar_unbind(rp, &rp->bindings[chp->slot]);
    }
    for (size_t j = 0; j < pp->nreplaced; j++)
        usipy_sip_registrar_unbind(rp, &rp->bindings[pp->replaced[j]]);
    for (size_t j = 0; j < pp->nchanges; j++) {
        const struct usipy_sip_registrar_change *chp = &pp->changes[j];

        if (chp->op != USIPY_SIP_REGISTRAR_OP_ADD &&
          chp->op != USIPY_SIP_REGISTRAR_OP_UPDATE)
            continue;
        rp->bindings[chp->slot] = chp->binding;
        if (rp->callbacks != NULL && rp->callbacks->bound != NULL)
            rp->callbacks->bound(rp->callbacks->arg, &rp->bindings[chp->slot]);
    }
}

static const struct usipy_sip_status *
usipy_sip_registrar_req_status(const struct usipy_sip_registrar *rp,
  const struct usipy_sip_register_req *reqp, int rval)
{

    switch (rval) {
    case USIPY_SIP_REGISTER_OK:
        break;

    case USIPY_SIP_REGISTER_ERR_NOSPC:
        return (&usipy_sip_registrar_server_error);

    default:
        return (&usipy_sip_registrar_bad_request);
    }
    if (reqp->to_uri->user.l == 0)
        return (&usipy_sip_registrar_not_found);
    if (rp->only_user != NULL && !usipy_str_eq(&reqp->to_uri->user, rp->only_user))
        return (&usipy_sip_registrar_forbidden);
    return (NULL);
}

int
usipy_sip_registrar_handle(struct usipy_sip_registrar *rp, struct usipy_sip_tm *tm,
  const struct usipy_sip_tm_handle_incoming_in *hin, const struct usipy_msg *msg,
  size_t *tx_indexp)
{
    struct usipy_sip_tm_new_uas_tr_params tp = {
      .request = msg,
      .timers = hin->timers,
      .peer = hin->peer,
      .local = hin->local,
    };
    struct usipy_sip_tm_uas_response_params resp = {0};
    struct usipy_sip_register_req req;
    struct usipy_sip_registrar_plan plan;
    struct usipy_sip_registrar_ok_hdrs ok_hdrs;
    char min_expires_hf[16];
    struct usipy_str min_expires_val;
    struct usipy_sip_tm_extra_header min_expires_hdr;
    const struct usipy_sip_status *errp;
    size_t tx_index;
    int rval;

    USIPY_DASSERT(rp != NULL);
    USIPY_DASSERT(tm != NULL);
    USIPY_DASSERT(hin != NULL);
    USIPY_DASSERT(msg != NULL);
    USIPY_DASSERT(tx_indexp != NULL);
    USIPY_DASSERT(rp->max_expires == 0 || rp->max_expires >= rp->min_expires);

    rval = usipy_sip_tm_new_uas_tr(tm, &tp, &tx_index);
    *tx_indexp = tx_index;
    if (rval != USIPY_SIP_TM_OK)
        return (rval);
    usipy_sip_registrar_reap(rp, hin->now_ms);
    /*
     * The one change to the request: its headers' parse (and the REGISTER's
     * Contacts) cached on its own heap, as a TM's handler of it would, the
     * message as received left as it is; so the cast.
     */
    rval = usipy_sip_register_req_parse((struct usipy_msg *)msg,
      (rp->dflt_expires != 0) ? rp->dflt_expires : USIPY_SIP_REGISTRAR_DFLT_EXPIRES,
      &req);
    errp = usipy_sip_registrar_req_status(rp, &req, rval);
    if (errp == NULL) {
        plan = (struct usipy_sip_registrar_plan){.req = &req};
        errp = usipy_sip_registrar_plan(rp, &plan, hin->now_ms);
    }
    if (errp == NULL) {
        if (usipy_sip_registrar_ok_contacts(rp, &plan, &ok_hdrs, hin->now_ms) != 0) {
            errp = &usipy_sip_registrar_server_error;
        } else {
            resp.status = &usipy_sip_res_ok;
            resp.extra_headers = ok_hdrs.hdrs;
            resp.nextra_headers = ok_hdrs.nhdrs;
            rval = usipy_sip_tm_send_uas_response(tm, tx_index, &resp);
            if (rval == USIPY_SIP_TM_OK) {
                /* The 200 on the transaction, the bindings in the table:
                 * usipy_sip_tm_run() sends it from there */
                usipy_sip_registrar_commit(rp, &plan);
                return (USIPY_SIP_TM_OK);
            }
            /* A UAS transaction of a fresh request answers, or the 200
             * doesn't fit it */
            USIPY_DASSERT(rval == USIPY_SIP_TM_ERR_NOSPC);
            errp = &usipy_sip_registrar_server_error;
        }
    }
    resp = (struct usipy_sip_tm_uas_response_params){.status = errp};
    if (errp == &usipy_sip_registrar_interval_too_brief) {
        int n = snprintf(min_expires_hf, sizeof(min_expires_hf), "%u",
          rp->min_expires);
        USIPY_DASSERT(n > 0 && (size_t)n < sizeof(min_expires_hf));
        min_expires_val = (struct usipy_str){.s.ro = min_expires_hf, .l = (size_t)n};
        min_expires_hdr = (struct usipy_sip_tm_extra_header){
          .hf_type = USIPY_HF_MINEXPIRES, .value_kind = USIPY_SIP_TM_EH_RAW,
          .value = &min_expires_val};
        resp.extra_headers = &min_expires_hdr;
        resp.nextra_headers = 1;
    }
    return (usipy_sip_tm_send_uas_response(tm, tx_index, &resp));
}
