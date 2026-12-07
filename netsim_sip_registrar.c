/* Digger Reloaded
   Copyright (c) Maksym Sobolyev <sobomax@sippysoft.com> */

#include "netsim_sip_internal.h"

#include <string.h>

#include "microsippy/src/usipy_tvpair.h"
#include "microsippy/src/usipy_sip_uri.h"
#include "microsippy/src/public/usipy_msg_heap.h"
#include "microsippy/src/public/usipy_platform.h"

#if NETSIM_PLATFORM_SUPPORTED

/*
 * The local registrar is microsippy's: the peers' bindings are its table,
 * a REGISTER is answered by usipy_sip_registrar_handle(), and NetSim only
 * turns what it binds into NETSIM_SIP_EVENT_REGISTERED and the bindings into
 * the targets of its INVITEs.
 */

static void
registrar_bound(void *arg, const struct usipy_sip_registrar_binding *bp)
{
  struct netsim_sip *sp = arg;

  /* One event a REGISTER, not one a Contact of it: registrar_handle()
     pushes it, of the address of record all of its Contacts are of */
  sp->reg_bound_aor_len = bp->aor_len;
  memcpy(sp->reg_bound_aor, bp->aor, bp->aor_len);
}

static void
registrar_unbound(void *arg, const struct usipy_sip_registrar_binding *bp)
{

  (void)arg;
  sip_log("peer binding removed user=%.*s contact=%.*s", (int)bp->aor_len,
    bp->aor, (int)bp->contact_len, bp->contact);
}

void
registrar_init(struct netsim_sip *sp)
{

  sp->registrar_cbs = (struct usipy_sip_registrar_callbacks){
    .arg = sp,
    .bound = registrar_bound,
    .unbound = registrar_unbound,
  };
  sp->registrar = (struct usipy_sip_registrar){
    .bindings = sp->registrar_bindings,
    .nbindings = NETSIM_SIP_MAX_REGISTERED,
    .only_user = (sp->cfg.peer_user.l != 0) ? &sp->cfg.peer_user : NULL,
    /* A peer is one UA: its last REGISTER's Contacts are where it is */
    .replace = true,
    .callbacks = &sp->registrar_cbs,
  };
}

void
registrar_handle(struct netsim_sip *sp,
  const struct usipy_sip_tm_handle_incoming_in *hin, const struct usipy_msg *msg)
{
  size_t tx_index;
  int rval;

  sp->reg_bound_aor_len = 0;
  rval = usipy_sip_registrar_handle(&sp->registrar, sp->tm, hin, msg,
    &tx_index);
  if (rval != USIPY_SIP_TM_OK)
    sip_log("REGISTER not answered rval=%d", rval);
  if (sp->reg_bound_aor_len != 0)
    event_push_registered(sp, &(const struct usipy_str){
      .s.ro = sp->reg_bound_aor,
      .l = sp->reg_bound_aor_len,
    });
}

bool
registrar_any_bound(const struct netsim_sip *sp)
{
  size_t i;

  for (i = 0; i < NETSIM_SIP_MAX_REGISTERED; i++) {
    if (sp->registrar_bindings[i].valid)
      return (true);
  }
  return (false);
}

/*
 * The binding an INVITE to peer_user goes to, and its target in *outp if
 * outp isn't NULL: the first of the user's bindings, in the slot order of
 * the registrar's table, that registrar_peer_target() takes. A binding it
 * doesn't take (NetSim sends over IPv4 only: one of an IPv6 Contact) is
 * skipped, and logged if outp is given, as it is for an INVITE. NULL if
 * the user has none.
 */
const struct usipy_sip_registrar_binding *
registrar_find(const struct netsim_sip *sp, const struct usipy_str *peer_user,
  struct netsim_sip_peer_target *outp)
{
  const struct usipy_sip_registrar_binding *bp = NULL;
  struct netsim_sip_peer_target pt;

  if (peer_user->l == 0)
    return (NULL);
  while ((bp = usipy_sip_registrar_find(&sp->registrar, peer_user, bp)) != NULL) {
    if (registrar_peer_target(bp, (outp != NULL) ? outp : &pt))
      return (bp);
    if (outp != NULL)
      sip_log("binding of '%.*s' to '%.*s' skipped: no IPv4 target",
        (int)peer_user->l, peer_user->s.ro, (int)bp->contact_len, bp->contact);
  }
  return (NULL);
}

/*
 * Where to send an INVITE to the peer of the binding: its numeric IPv4
 * host as the registrar has it, else (a name, which the registrar doesn't
 * resolve) the Contact's host, resolved (to IPv4) when it is sent to.
 * false if the Contact has no host that fits, or is of an IPv6 one:
 * NetSim's socket is IPv4's.
 */
bool
registrar_peer_target(const struct usipy_sip_registrar_binding *bp,
  struct netsim_sip_peer_target *outp)
{
  char heapbuf[512];
  size_t cpts[2];
  struct usipy_msg_heap heap;
  const struct usipy_sip_uri *urip;

  memset(outp, '\0', sizeof(*outp));
  outp->contact_uri = (struct usipy_str){.s.ro = bp->contact,
    .l = bp->contact_len};
  if (usipy_sip_registrar_binding_target(bp, &outp->target) == 0)
    return (outp->target.af == AF_INET);
  usipy_msg_heap_init(&heap, heapbuf, sizeof(heapbuf), cpts,
    sizeof(cpts) / sizeof(cpts[0]));
  urip = usipy_sip_uri_parse(&heap, &outp->contact_uri);
  if (urip == NULL || urip->host.l == 0 || urip->host.l >= sizeof(outp->host))
    return (false);
  memcpy(outp->host, urip->host.s.ro, urip->host.l);
  outp->target = (struct usipy_sip_tm_addr){
    .af = AF_INET,
    .port = (uint16_t)((urip->port != 0) ? urip->port : DEFAULT_UDP_PORT),
    .transport = USIPY_SIP_TM_TRANSPORT_UDP,
    .host = {.s.ro = outp->host, .l = urip->host.l},
  };
  return (true);
}

#endif
