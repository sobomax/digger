#pragma once

#include <stddef.h>

#include "public/usipy_msg_heap.h"
#include "usipy_sip_hdr.h"

#define USIPY_SIP_MSG_NHDRS_HINT (30)

struct usipy_msg;

/*
 * A header of a message parsed without a change to the message: the
 * message's own parse of it, if it has all of the header's kind parsed,
 * else one into hp. 0, or -1 if it can't be.
 */
int usipy_sip_msg_hdr_parse_ro(const struct usipy_msg *,
  const struct usipy_sip_hdr *, struct usipy_msg_heap *hp,
  union usipy_sip_hdr_parsed *);

/* The first header of mp of the type hf_type, or NULL if it has none. */
const struct usipy_sip_hdr *usipy_sip_msg_first_hdr(const struct usipy_msg *,
  int hf_type);

static inline size_t
usipy_sip_msg_extra_heap_size(size_t raw_len)
{
    const size_t min_extra = sizeof(struct usipy_sip_hdr) *
      USIPY_SIP_MSG_NHDRS_HINT;

    return (USIPY_ALIGNED_SIZE(raw_len < min_extra ? min_extra : raw_len));
}
