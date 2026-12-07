#pragma once

#include <stdint.h>

#include "usipy_sip_tm.h"

struct usipy_msg;
struct usipy_msg_heap;
struct usipy_str;

#define USIPY_SIP_TM_ID_SEED_HEXLEN 16u

/*
 * The ids of a process for the TM's id policy: random seeds, and the
 * number of the ids given out of them, which each id the policy gives has
 * appended, so that each transaction has a branch of its own and each
 * request outside a dialog a From tag and a Call-ID of its own (RFC 3261
 * 8.1.1). call_id_s is the seed's Call-ID itself, for the caller's
 * REGISTERs to keep (10.2).
 */
struct usipy_sip_tm_production_ids {
    char branch_seed[USIPY_SIP_TM_ID_SEED_HEXLEN + 1];
    char local_tag[USIPY_SIP_TM_ID_SEED_HEXLEN + 1];
    char call_id[96];
    struct usipy_str call_id_s;
    uint64_t seq;
};

void usipy_sip_tm_reap_terminated(struct usipy_sip_tm *tm);
int usipy_sip_tm_production_ids_init(struct usipy_sip_tm_production_ids *);
/* A usipy_sip_tm_id_policy_cb, its arg a usipy_sip_tm_production_ids */
int usipy_sip_tm_production_id_policy(void *, struct usipy_msg_heap *,
  const struct usipy_sip_tm_id_policy_in *,
  struct usipy_sip_tm_id_policy_out *);
/*
 * A 401 (407) msg of the UAC transaction tx_index answered: the
 * transaction's request sent again as the next transaction, with the
 * first WWW- (Proxy-) Authenticate's challenge answered by an
 * Authorization (Proxy-Authorization) of the username and password, of
 * qop, if the challenge has any, and the nbase_hdrs extra headers. msg is
 * left as it is. USIPY_SIP_TM_OK, USIPY_SIP_TM_ERR_UNSUPPORTED if msg is
 * neither, USIPY_SIP_TM_ERR_NOT_FOUND if it has no challenge, else the
 * TM's error.
 */
int usipy_sip_tm_reply_auth(struct usipy_sip_tm *, size_t tx_index,
  const struct usipy_msg *msg, const struct usipy_str *username,
  const struct usipy_str *password, const struct usipy_str *qop,
  const struct usipy_sip_tm_extra_header *base_hdrsp, size_t nbase_hdrs);
