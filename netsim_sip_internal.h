/* Digger Reloaded
   Copyright (c) Maksym Sobolyev <sobomax@sippysoft.com> */

#ifndef NETSIM_SIP_INTERNAL_H
#define NETSIM_SIP_INTERNAL_H

#include "netsim_sip.h"

#if NETSIM_PLATFORM_SUPPORTED

#include "microsippy/src/public/usipy_sip_msg.h"
#include "microsippy/src/public/usipy_sip_registrar.h"
#include "microsippy/src/public/usipy_sip_tm.h"
#include "microsippy/src/public/usipy_sip_tm_utils.h"
#include "microsippy/src/public/usipy_sip_ua.h"
#include "microsippy/src/public/usipy_sip_ua_utils.h"
#include "microsippy/src/public/usipy_str.h"

#define NETSIM_SIP_EVENTS 16
#define NETSIM_SIP_MAX_TX 32

struct netsim_sip_call_req {
  bool valid;
  uint64_t session_nonce;
  uint32_t local_stream_ssrc;
  int local_player;
  char target_user_buf[NETSIM_SIP_USER_BUFSIZE];
  struct usipy_str target_user;
  char sdp_buf[NETSIM_SIP_SDP_BUFSIZE];
  struct usipy_str sdp;
  /* Busy (486), see busy_retry(): when to call again (0 for right away),
     and till when it's worth it */
  uint64_t retry_at_ms;
  uint64_t busy_until_ms;
};

/* Where to send an INVITE to a peer of the local registrar's */
struct netsim_sip_peer_target {
  struct usipy_str contact_uri;
  struct usipy_sip_tm_addr target;
  char host[NETSIM_SIP_HOST_BUFSIZE];
};

struct netsim_sip {
  netsim_socket_t sock;
  struct netsim_sip_config cfg;
  struct usipy_sip_tm_production_ids production_ids;
  struct usipy_sip_tm *tm;
  struct usipy_sip_ua *ua;
  struct usipy_str username;
  struct usipy_str password;
  struct usipy_str qop;
  struct usipy_str request_uri;
  struct usipy_str call_id;
  struct usipy_sip_tm_addr server_addr;
  char local_host[NETSIM_SIP_HOST_BUFSIZE];
  char local_port[NETSIM_SIP_PORT_BUFSIZE];
  char incoming_local_host[NETSIM_SIP_HOST_BUFSIZE];
  char server_uri_host[NETSIM_SIP_HOST_BUFSIZE];
  char request_uri_buf[NETSIM_SIP_URI_BUFSIZE];
  uint32_t next_invite_cseq;
  size_t invite_index;
  struct usipy_sip_register_state reg;
  bool reg_active;
  bool ua_reset_needed;
  bool stop;
  bool error;
  struct netsim_sip_call_req pending_call;
  struct netsim_sip_call_req answered_call;
  /* The local registrar (local_registrar_mode()) and its peers' bindings */
  struct usipy_sip_registrar registrar;
  struct usipy_sip_registrar_callbacks registrar_cbs;
  struct usipy_sip_registrar_binding registrar_bindings[NETSIM_SIP_MAX_REGISTERED];
  /* The address of record a REGISTER being handled bound, 0: none */
  size_t reg_bound_aor_len;
  char reg_bound_aor[USIPY_SIP_REGISTRAR_AOR_MAX];
  struct netsim_sip_session pending_remote;
  struct netsim_sip_session current;
  enum usipy_sip_tm_role current_role;
  struct netsim_sip_session disconnecting;
  enum usipy_sip_tm_role disconnecting_role;
  struct netsim_sip_event events[NETSIM_SIP_EVENTS];
  size_t ev_head;
  size_t ev_tail;
  size_t ev_len;
  /* Whether the session (its media) is live, see netsim_sip_set_liveness() */
  bool (*live)(void *);
  void *live_arg;
};

bool local_registrar_mode(const struct netsim_sip *sp);
void event_push_registered(struct netsim_sip *sp,
  const struct usipy_str *peer_user);
void registrar_init(struct netsim_sip *sp);
void registrar_handle(struct netsim_sip *sp,
  const struct usipy_sip_tm_handle_incoming_in *hin, const struct usipy_msg *msg);
bool registrar_any_bound(const struct netsim_sip *sp);
const struct usipy_sip_registrar_binding *registrar_find(
  const struct netsim_sip *sp, const struct usipy_str *peer_user,
  struct netsim_sip_peer_target *outp);
bool registrar_peer_target(const struct usipy_sip_registrar_binding *bp,
  struct netsim_sip_peer_target *outp);
void sip_log(const char *fmt, ...) __attribute__ ((format (printf, 1, 2)));

#endif

#endif
