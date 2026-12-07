#include <limits.h>
#include <string.h>

#include "public/usipy_str.h"

/*
 * The first dlm in x, NULL if none. An empty usipy_str may be
 * USIPY_STR_NULL, whose pointer is NULL, which memchr() is not to be
 * given, even for no bytes.
 */
static const char *
usipy_str_chr(const struct usipy_str *x, unsigned char dlm)
{

    if (x->l == 0)
        return (NULL);
    return (memchr(x->s.ro, dlm, x->l));
}

int
usipy_str_split(const struct usipy_str *x, unsigned char dlm,
  struct usipy_str *y, struct usipy_str *z)
{
    const char *r;

    r = usipy_str_chr(x, dlm);
    if (r == NULL)
        return (-1);
    y->l = r - x->s.ro;
    z->l = x->l - y->l - 1;
    y->s.ro = (y->l > 0) ? x->s.ro : NULL;
    z->s.ro = (z->l > 0) ? (r + 1) : NULL;

    return (0);
}

int
usipy_str_split_elem(struct usipy_str *iter, unsigned char dlm,
  struct usipy_str *crt)
{
    const char *r;
    struct usipy_str left, right;


    r = usipy_str_chr(iter, dlm);
    if (r == NULL)
        return (-1);

    left.l = r - iter->s.ro;
    left.s.ro = iter->s.ro;
    usipy_str_ltrm_e(&left);
    *crt = (left.l == 0) ? USIPY_STR_NULL : left;
    right.l = iter->l - (r - iter->s.ro) - 1;
    right.s.ro = r + 1;
    usipy_str_ltrm_b(&right);
    *iter = (right.l == 0) ? USIPY_STR_NULL : right;

    return (0);
}

int
usipy_str_split_elem_nlws(struct usipy_str *iter, unsigned char dlm,
  struct usipy_str *crt)
{
    const char *r;
    struct usipy_str left, right;


    r = usipy_str_chr(iter, dlm);
    if (r == NULL)
        return (-1);

    left.l = r - iter->s.ro;
    left.s.ro = iter->s.ro;
    *crt = (left.l == 0) ? USIPY_STR_NULL : left;
    right.l = iter->l - (r - iter->s.ro) - 1;
    right.s.ro = r + 1;
    *iter = (right.l == 0) ? USIPY_STR_NULL : right;

    return (0);
}

int
usipy_str_split3(const struct usipy_str *x, unsigned char dlm,
  struct usipy_str *y, struct usipy_str *z, struct usipy_str *w)
{
    const char *r[2];
    size_t nremain;

    r[0] = usipy_str_chr(x, dlm);
    if (r[0] == NULL)
        return (-1);
    nremain = x->s.ro + x->l - (r[0] + 1);
    if (nremain == 0)
        return (-1);
    r[1] = memchr(r[0] + 1, dlm, nremain);
    if (r[1] == NULL)
        return (-1);
    y->l = r[0] - x->s.ro;
    z->l = r[1] - r[0] - 1;
    w->l = x->l - y->l - z->l - 2;
    y->s.ro = (y->l > 0) ? x->s.ro : NULL;
    z->s.ro = (z->l > 0) ? (r[0] + 1) : NULL;
    w->s.ro = (w->l > 0) ? (r[1] + 1) : NULL;

    return (0);
}

int
usipy_str_atoui_range(const struct usipy_str *x, unsigned int *res,
  unsigned int min, unsigned int max)
{
    unsigned int r = 0, d;
    const char *cp;

    /* No digits are no number, and an empty one's pointer may be NULL */
    if (x->l == 0)
        return (-1);
    for (cp = x->s.ro; cp < (x->s.ro + x->l); cp++) {
        if (*cp > '9' || *cp < '0')
            return -1;
        d = (unsigned char)(*cp - '0');
        if (r > (UINT_MAX - d) / 10)
            return -1; /* Too big for an unsigned int */
        r = r * 10 + d;
    }
    if (r < min || (max >= min && r > max)) {
        return -1;
    }
    *res = r;
    return (0);
}

int
usipy_str_splitlws(const struct usipy_str *ivp, struct usipy_str *ovp1,
  struct usipy_str *ovp2)
{
    const char *cp;

    /* An empty one has no LWS, and its pointer may be NULL */
    if (ivp->l == 0)
        return (-1);
    for (cp = ivp->s.ro; cp < (ivp->s.ro + ivp->l); cp++) {
        if (USIPY_ISLWS(*cp))
            goto lws_found;
    }
    return (-1);
lws_found:
    ovp1->s.ro = ivp->s.ro;
    ovp1->l = cp - ivp->s.ro;
    ovp2->s.ro = cp + 1;
    ovp2->l = ivp->l - ovp1->l - 1;
    usipy_str_ltrm_b(ovp2);
    return (0);
}

int
usipy_str_eq(const struct usipy_str *a, const struct usipy_str *b)
{
    if (a->l != b->l) {
        return (0);
    }
    if (a->l == 0) {
        return (1);
    }
    return (memcmp(a->s.ro, b->s.ro, a->l) == 0);
}
