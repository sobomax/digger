#include <string.h>

#include "external/mackron_md5/md5.h"
#include "public/usipy_msg_heap.h"
#include "public/usipy_platform.h"
#include "public/usipy_str.h"
#include "public/usipy_sip_msg.h"
#include "public/usipy_sip_tm_utils.h"
#include "usipy_sip_hdr.h"
#include "usipy_sip_hdr_auth.h"
#include "usipy_sip_hdr_db.h"
#include "usipy_sip_msg_priv.h"
#include "usipy_sip_tm_priv.h"

/*
 * Room for a challenge's parse. It points into the message: its size is
 * a fixed part plus a struct usipy_tvpair a param, some 28 params here.
 */
#define USIPY_SIP_TM_CHALLENGE_SCRATCH 1024

void
usipy_sip_tm_reap_terminated(struct usipy_sip_tm *tm)
{
    size_t i, nactive;

    if (tm == NULL) {
        return;
    }
    nactive = usipy_sip_tm_nactive(tm);
    if (nactive == 0) {
        return;
    }
    for (i = 0; i < tm->max_transactions; i++) {
        const struct usipy_sip_tm_tx *txp = usipy_sip_tm_get_transaction(tm, i);

        if (txp != NULL && txp->state == USIPY_SIP_TM_STATE_TERMINATED) {
            (void)usipy_sip_tm_drop_transaction(tm, i);
        }
    }
}

int
usipy_sip_tm_production_ids_init(struct usipy_sip_tm_production_ids *idsp)
{
    md5_context ctx;
    unsigned char seed[MD5_SIZE];
    unsigned char hash[MD5_SIZE];
    char hash_hex[MD5_SIZE_FORMATTED];

    if (idsp == NULL) {
        return (-1);
    }
    if (usipy_platform_random_fill(seed, sizeof(seed)) != 0) {
        return (-1);
    }
    md5_init(&ctx);
    md5_update(&ctx, seed, sizeof(seed));
    md5_finalize(&ctx, hash);
    md5_format(hash_hex, sizeof(hash_hex), hash);
    memcpy(idsp->branch_seed, hash_hex, USIPY_SIP_TM_ID_SEED_HEXLEN);
    idsp->branch_seed[USIPY_SIP_TM_ID_SEED_HEXLEN] = '\0';
    memcpy(idsp->local_tag, hash_hex + USIPY_SIP_TM_ID_SEED_HEXLEN,
      USIPY_SIP_TM_ID_SEED_HEXLEN);
    idsp->local_tag[USIPY_SIP_TM_ID_SEED_HEXLEN] = '\0';
    memcpy(idsp->call_id, hash_hex, sizeof(hash_hex));
    idsp->call_id_s = (struct usipy_str){
      .s.ro = idsp->call_id,
      .l = sizeof(hash_hex) - 1,
    };
    idsp->seq = 0;
    return (0);
}

int
usipy_sip_tm_production_id_policy(void *arg, struct usipy_msg_heap *mhp,
  const struct usipy_sip_tm_id_policy_in *inp,
  struct usipy_sip_tm_id_policy_out *outp)
{
    struct usipy_sip_tm_production_ids *idsp = arg;
    unsigned long long seq;

    if (idsp == NULL || mhp == NULL || inp == NULL || outp == NULL) {
        return (-1);
    }
    seq = (unsigned long long)++idsp->seq;
    if (usipy_msg_heap_sprintf(mhp, &outp->branch, "z9hG4bK-%.*s-%llx",
      USIPY_SIP_TM_ID_SEED_HEXLEN, idsp->branch_seed, seq) != 0) {
        return (-1);
    }
    if (usipy_msg_heap_sprintf(mhp, &outp->call_id, "%.*s-%llx",
      USIPY_SFMT(&idsp->call_id_s), seq) != 0) {
        return (-1);
    }
    if (usipy_msg_heap_sprintf(mhp, &outp->local_tag, "%.*s-%llx",
      USIPY_SIP_TM_ID_SEED_HEXLEN, idsp->local_tag, seq) != 0) {
        return (-1);
    }
    return (0);
}

int
usipy_sip_tm_reply_auth(struct usipy_sip_tm *tm, size_t tx_index,
  const struct usipy_msg *msg, const struct usipy_str *usernamep,
  const struct usipy_str *passwordp, const struct usipy_str *qopp,
  const struct usipy_sip_tm_extra_header *base_hdrsp, size_t nbase_hdrs)
{
    struct usipy_sip_tm_extra_header *hdrsp;
    const struct usipy_str *effective_qopp;
    const struct usipy_sip_hdr *chp;
    union usipy_sip_hdr_parsed challenge;
    uint8_t challenge_hf_type, auth_hf_type;
    char challenge_storage[USIPY_SIP_TM_CHALLENGE_SCRATCH];
    char auth_storage[1024];
    size_t auth_cpts[4];
    struct usipy_msg_heap challenge_heap, auth_heap;
    int rval;

    if (tm == NULL || msg == NULL || usernamep == NULL || passwordp == NULL ||
      (nbase_hdrs != 0 && base_hdrsp == NULL)) {
        return (USIPY_SIP_TM_ERR_INVAL);
    }
    switch (msg->sline.parsed.sl.status.code) {
    case 401:
        challenge_hf_type = USIPY_HF_WWWAUTHENTICATE;
        auth_hf_type = USIPY_HF_AUTHORIZATION;
        break;

    case 407:
        challenge_hf_type = USIPY_HF_PROXYAUTHENTICATE;
        auth_hf_type = USIPY_HF_PROXYAUTHORIZATION;
        break;

    default:
        return (USIPY_SIP_TM_ERR_UNSUPPORTED);
    }
    chp = usipy_sip_msg_first_hdr(msg, challenge_hf_type);
    if (chp == NULL) {
        return (USIPY_SIP_TM_ERR_NOT_FOUND);
    }
    /*
     * The challenge parsed (if msg hasn't) into a scratch of its own, not
     * to take any of the room of the answer's heap.
     */
    usipy_msg_heap_init(&challenge_heap, challenge_storage,
      sizeof(challenge_storage), NULL, 0);
    if (usipy_sip_msg_hdr_parse_ro(msg, chp, &challenge_heap, &challenge) != 0) {
        return (USIPY_SIP_TM_ERR_PARSE);
    }
    usipy_msg_heap_init(&auth_heap, auth_storage, sizeof(auth_storage),
      auth_cpts, sizeof(auth_cpts) / sizeof(auth_cpts[0]));
    effective_qopp = (challenge.auth->qop.l != 0 ? qopp : NULL);
    hdrsp = __builtin_alloca(sizeof(*hdrsp) * (nbase_hdrs + 1));
    if (nbase_hdrs != 0) {
        memcpy(hdrsp, base_hdrsp, sizeof(*hdrsp) * nbase_hdrs);
    }
    rval = usipy_sip_tm_gen_authz_hf(tm, tx_index, auth_hf_type, &auth_heap,
      challenge.auth, usernamep, passwordp, NULL, effective_qopp, &hdrsp[nbase_hdrs]);
    if (rval == USIPY_SIP_TM_OK) {
        rval = usipy_sip_tm_next_transaction(tm, tx_index, NULL, hdrsp, nbase_hdrs + 1);
    }
    return (rval);
}
