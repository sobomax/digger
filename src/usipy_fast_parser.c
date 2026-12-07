#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "usipy_endian.h"

#include "public/usipy_str.h"
#include "usipy_fast_parser.h"

int
usipy_fp_classify(const struct usipy_fast_parser *fp, const struct usipy_str *sp)
{
    uint32_t cval, res;

    res = sp->l;
    for (size_t i = 0; i < sp->l; i += sizeof(cval)) {
        size_t remain = sp->l - i;
        if (remain < sizeof(cval)) {
            cval = 0;
            memcpy(&cval, sp->s.ro + i, remain);
        } else {
            memcpy(&cval, sp->s.ro + i, sizeof(cval));
        }
        /* Convert to lower case */
        cval = HTOLE(cval | 0x20202020);
        /* Apply Magick */
        cval ^= fp->magic;
        res += cval;
    }
    /*
     * No shift as wide as res, or wider: the hash of a name longer than
     * that is what x86 has always taken it to be, the shift's count modulo
     * the width. No name of the tables is that long, and those of the ids a
     * hash gives are checked.
     */
    if (sp->l > 1)
        res >>= (sp->l - 1) % (sizeof(res) * 8);
    return (fp->toid[res & 0xff]);
}
