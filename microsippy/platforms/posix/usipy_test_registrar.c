#include <sys/socket.h>
#include <sys/un.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <unistd.h>

#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "public/microsippy.h"
#include "public/usipy_sip_register.h"
#include "public/usipy_sip_registrar.h"
#include "public/usipy_sip_tm_sockaddr.h"
#include "public/usipy_sip_tm_utils.h"
#include "usipy_tvpair.h"
#include "usipy_sip_uri.h"

#define ASSERT_CALL_EQ(expr, expected) do { \
    int assert_rval = (expr); \
    assert(assert_rval == (expected)); \
} while (0)

static int
str_is(const struct usipy_str *sp, const char *s)
{

    return (sp->l == strlen(s) && memcmp(sp->s.ro, s, sp->l) == 0);
}

static int
raw_has(const char *raw, size_t len, const char *s)
{
    const size_t sl = strlen(s);

    for (size_t i = 0; i + sl <= len; i++) {
        if (memcmp(raw + i, s, sl) == 0) {
            return (1);
        }
    }
    return (0);
}

static size_t
raw_count(const char *raw, size_t len, const char *s)
{
    const size_t sl = strlen(s);
    size_t n = 0;

    for (size_t i = 0; i + sl <= len; i++) {
        if (memcmp(raw + i, s, sl) == 0) {
            n++;
        }
    }
    return (n);
}

/*
 * A REGISTER of user's (none if empty) to the registrar, hdrs its Contact
 * and Expires headers
 */
static size_t
build_register(char *buf, size_t len, const char *branch, const char *user,
  const char *call_id, unsigned int cseq, const char *hdrs)
{
    const char *at = (user[0] != '\0') ? "@" : "";
    int n;

    n = snprintf(buf, len,
      "REGISTER sip:registrar.example.test SIP/2.0\r\n"
      "Via: SIP/2.0/UDP 198.51.100.10:5060;branch=z9hG4bK-%s\r\n"
      "Max-Forwards: 70\r\n"
      "From: <sip:%s%sexample.test>;tag=f-%s\r\n"
      "To: <sip:%s%sexample.test>\r\n"
      "Call-ID: %s\r\n"
      "CSeq: %u REGISTER\r\n"
      "%s"
      "Content-Length: 0\r\n"
      "\r\n", branch, user, at, branch, user, at, call_id, cseq, hdrs);
    assert(n > 0 && (size_t)n < len);
    return ((size_t)n);
}

static struct usipy_msg *
parse_register(char *buf, size_t len, const char *hdrs)
{
    struct usipy_msg_parse_err perr = USIPY_MSG_PARSE_ERR_init;
    struct usipy_msg *msg;
    size_t n;

    n = build_register(buf, len, "p1", "alice", "reg-p@example.test", 7, hdrs);
    msg = usipy_sip_msg_ctor_fromwire(buf, n, &perr);
    assert(msg != NULL);
    return (msg);
}

static void
test_msg_from_to_uri(void)
{
    static const char msgbuf[] =
      "REGISTER sip:registrar.example.test SIP/2.0\r\n"
      "Via: SIP/2.0/UDP 198.51.100.10:5060;branch=z9hG4bK-ft\r\n"
      "From: \"Bob\" <sip:bob@example.test:5070>;tag=f1\r\n"
      "To: <sip:alice@example.test>\r\n"
      "Call-ID: ft@example.test\r\n"
      "CSeq: 1 REGISTER\r\n"
      "Content-Length: 0\r\n"
      "\r\n";
    static const char noto[] =
      "OPTIONS sip:registrar.example.test SIP/2.0\r\n"
      "Via: SIP/2.0/UDP 198.51.100.10:5060;branch=z9hG4bK-ft2\r\n"
      "From: <sip:bob@example.test>;tag=f1\r\n"
      "Call-ID: ft2@example.test\r\n"
      "CSeq: 1 OPTIONS\r\n"
      "Content-Length: 0\r\n"
      "\r\n";
    struct usipy_msg_parse_err perr = USIPY_MSG_PARSE_ERR_init;
    const struct usipy_sip_uri *up;
    struct usipy_msg *msg;

    msg = usipy_sip_msg_ctor_fromwire(msgbuf, sizeof(msgbuf) - 1, &perr);
    assert(msg != NULL);
    ASSERT_CALL_EQ(usipy_sip_msg_get_from_uri(msg, &up), 0);
    assert(str_is(&up->user, "bob"));
    assert(str_is(&up->host, "example.test"));
    assert(up->port == 5070);
    ASSERT_CALL_EQ(usipy_sip_msg_get_to_uri(msg, &up), 0);
    assert(str_is(&up->user, "alice"));
    usipy_sip_msg_dtor(msg);

    msg = usipy_sip_msg_ctor_fromwire(noto, sizeof(noto) - 1, &perr);
    assert(msg != NULL);
    ASSERT_CALL_EQ(usipy_sip_msg_get_to_uri(msg, &up), -1);
    ASSERT_CALL_EQ(usipy_sip_msg_get_from_uri(msg, &up), 0);
    assert(str_is(&up->user, "bob"));
    usipy_sip_msg_dtor(msg);
}

static void
test_register_req_parse(void)
{
    static const struct {
        const char *hdrs;
        int rval;
    } bad[] = {
        {"Contact: *\r\n", USIPY_SIP_REGISTER_ERR_WILDCARD},
        {"Contact: *\r\nExpires: 60\r\n", USIPY_SIP_REGISTER_ERR_WILDCARD},
        {"Contact: *\r\nContact: <sip:alice@192.0.2.1>\r\nExpires: 0\r\n",
          USIPY_SIP_REGISTER_ERR_WILDCARD},
        {"Contact: <sip:alice@192.0.2.1>\r\nExpires: soon\r\n",
          USIPY_SIP_REGISTER_ERR_EXPIRES},
        {"Contact: <sip:alice@192.0.2.1>\r\nExpires: \r\n",
          USIPY_SIP_REGISTER_ERR_EXPIRES},
        {"Contact: <sip:alice@192.0.2.1>;expires=abc\r\n",
          USIPY_SIP_REGISTER_ERR_CONTACT},
        {"Contact: <sip:alice@192.0.2.1>;expires=-1\r\n",
          USIPY_SIP_REGISTER_ERR_CONTACT},
        {"Contact: <sip:alice@192.0.2.1>;q=1.5\r\n", USIPY_SIP_REGISTER_ERR_CONTACT},
        {"Contact: <sip:alice@192.0.2.1>;q=0.1234\r\n", USIPY_SIP_REGISTER_ERR_CONTACT},
        {"Contact: <sip:alice@192.0.2.1>;q=2\r\n", USIPY_SIP_REGISTER_ERR_CONTACT},
        {"Contact: <sip:alice@>\r\n", USIPY_SIP_REGISTER_ERR_CONTACT},
    };
    static const char options[] =
      "OPTIONS sip:registrar.example.test SIP/2.0\r\n"
      "Via: SIP/2.0/UDP 198.51.100.10:5060;branch=z9hG4bK-o\r\n"
      "From: <sip:alice@example.test>;tag=f1\r\n"
      "To: <sip:alice@example.test>\r\n"
      "Call-ID: o@example.test\r\n"
      "CSeq: 1 OPTIONS\r\n"
      "Content-Length: 0\r\n"
      "\r\n";
    struct usipy_msg_parse_err perr = USIPY_MSG_PARSE_ERR_init;
    struct usipy_sip_register_req req;
    struct usipy_msg *msg;
    char buf[1024];

    /* Each Contact's expires: its parameter's, else the Expires header's */
    msg = parse_register(buf, sizeof(buf),
      "Contact: <sip:alice@192.0.2.10:5060>;expires=600;q=0.25, "
      "<sip:alice@192.0.2.11>\r\n"
      "Contact: <sip:alice@[2001:db8::1]:5070>;q=1\r\n"
      "Expires: 120\r\n");
    ASSERT_CALL_EQ(usipy_sip_register_req_parse(msg, 3600, &req), USIPY_SIP_REGISTER_OK);
    assert(str_is(&req.to_uri->user, "alice"));
    assert(str_is(&req.from_uri->user, "alice"));
    assert(str_is(&req.call_id, "reg-p@example.test"));
    assert(req.cseq == 7);
    assert(!req.wildcard);
    assert(req.ncontacts == 3);
    assert(str_is(&req.contacts[0].uri->host, "192.0.2.10"));
    assert(req.contacts[0].expires == 600);
    assert(req.contacts[0].expires_src == USIPY_SIP_REGISTER_EXPIRES_PARAM);
    assert(req.contacts[0].q.has && req.contacts[0].q.milli == 250);
    assert(str_is(&req.contacts[1].uri->host, "192.0.2.11"));
    assert(req.contacts[1].expires == 120);
    assert(req.contacts[1].expires_src == USIPY_SIP_REGISTER_EXPIRES_HEADER);
    assert(!req.contacts[1].q.has);
    assert(str_is(&req.contacts[2].uri->host, "[2001:db8::1]"));
    assert(req.contacts[2].uri->port == 5070);
    assert(req.contacts[2].q.has && req.contacts[2].q.milli == 1000);
    usipy_sip_msg_dtor(msg);

    /* Neither: the default; delta-seconds over 2^32-1 are 2^32-1 */
    msg = parse_register(buf, sizeof(buf),
      "Contact: <sip:alice@192.0.2.10>\r\n"
      "Contact: <sip:alice@192.0.2.12>;expires=99999999999\r\n");
    ASSERT_CALL_EQ(usipy_sip_register_req_parse(msg, 3600, &req), USIPY_SIP_REGISTER_OK);
    assert(req.ncontacts == 2);
    assert(req.contacts[0].expires == 3600);
    assert(req.contacts[0].expires_src == USIPY_SIP_REGISTER_EXPIRES_DEFAULT);
    assert(req.contacts[1].expires == UINT32_MAX);
    usipy_sip_msg_dtor(msg);

    /* No Contact: a query */
    msg = parse_register(buf, sizeof(buf), "");
    ASSERT_CALL_EQ(usipy_sip_register_req_parse(msg, 3600, &req), USIPY_SIP_REGISTER_OK);
    assert(!req.wildcard && req.ncontacts == 0);
    usipy_sip_msg_dtor(msg);

    /* Contact: * with Expires: 0, the only Contact */
    msg = parse_register(buf, sizeof(buf), "Contact: *\r\nExpires: 0\r\n");
    ASSERT_CALL_EQ(usipy_sip_register_req_parse(msg, 3600, &req), USIPY_SIP_REGISTER_OK);
    assert(req.wildcard && req.ncontacts == 0);
    usipy_sip_msg_dtor(msg);

    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        msg = parse_register(buf, sizeof(buf), bad[i].hdrs);
        ASSERT_CALL_EQ(usipy_sip_register_req_parse(msg, 3600, &req), bad[i].rval);
        usipy_sip_msg_dtor(msg);
    }

    msg = usipy_sip_msg_ctor_fromwire(options, sizeof(options) - 1, &perr);
    assert(msg != NULL);
    ASSERT_CALL_EQ(usipy_sip_register_req_parse(msg, 3600, &req),
      USIPY_SIP_REGISTER_ERR_METHOD);
    usipy_sip_msg_dtor(msg);
}

/*
 * A 200's Contacts the UA can't make out, and an Expires it can't, are not
 * taken for its own.
 */
static void
test_register_res_expires_bad_contacts(void)
{
    static const char msgbuf[] =
      "SIP/2.0 200 OK\r\n"
      "Via: SIP/2.0/UDP 127.0.0.1;branch=z9hG4bK-a\r\n"
      "From: <sip:alice@example.test>;tag=f1\r\n"
      "To: <sip:alice@example.test>;tag=t1\r\n"
      "Call-ID: reg-1@example.test\r\n"
      "CSeq: 1 REGISTER\r\n"
      "Contact: <sip:alice@>;expires=30\r\n"
      "Contact: <sip:carol@example.test>;expires=abc\r\n"
      "Contact: <sip:alice@example.test>;expires=90\r\n"
      "Expires: soon\r\n"
      "Content-Length: 0\r\n"
      "\r\n";
    struct usipy_msg_parse_err perr = USIPY_MSG_PARSE_ERR_init;
    const struct usipy_str alice = USIPY_2STR("alice");
    const struct usipy_str carol = USIPY_2STR("carol");
    struct usipy_msg *msg;
    unsigned int expires = 0;

    msg = usipy_sip_msg_ctor_fromwire(msgbuf, sizeof(msgbuf) - 1, &perr);
    assert(msg != NULL);
    /* An Expires it can't parse: the response's not to be taken */
    ASSERT_CALL_EQ(usipy_sip_register_res_expires(msg, &alice, &expires), -1);
    ASSERT_CALL_EQ(usipy_sip_register_res_expires(msg, &carol, &expires), -1);
    usipy_sip_msg_dtor(msg);

    /* A good Expires, a Contact the UA can't make out: the header's */
    static const char msgbuf2[] =
      "SIP/2.0 200 OK\r\n"
      "Via: SIP/2.0/UDP 127.0.0.1;branch=z9hG4bK-b\r\n"
      "From: <sip:alice@example.test>;tag=f1\r\n"
      "To: <sip:alice@example.test>;tag=t1\r\n"
      "Call-ID: reg-2@example.test\r\n"
      "CSeq: 1 REGISTER\r\n"
      "Contact: <sip:alice@>;expires=90\r\n"
      "Expires: 300\r\n"
      "Content-Length: 0\r\n"
      "\r\n";
    msg = usipy_sip_msg_ctor_fromwire(msgbuf2, sizeof(msgbuf2) - 1, &perr);
    assert(msg != NULL);
    ASSERT_CALL_EQ(usipy_sip_register_res_expires(msg, &alice, &expires), 0);
    assert(expires == 300);
    usipy_sip_msg_dtor(msg);
}

static void
test_tm_addr_sockaddr(void)
{
    char hbuf[USIPY_SIP_TM_ADDR_HOSTBUF_SIZE];
    struct sockaddr_in sin = {.sin_family = AF_INET, .sin_port = htons(5060)};
    struct sockaddr_in6 sin6 = {.sin6_family = AF_INET6, .sin6_port = htons(5070)};
    struct sockaddr_un sunx = {.sun_family = AF_UNIX};
    struct sockaddr_storage ss;
    struct usipy_sip_tm_addr a;
    socklen_t slen;

    assert(inet_pton(AF_INET, "192.0.2.1", &sin.sin_addr) == 1);
    ASSERT_CALL_EQ(usipy_sip_tm_addr_from_sockaddr((const struct sockaddr *)&sin,
      sizeof(sin), USIPY_SIP_TM_TRANSPORT_UDP, hbuf, sizeof(hbuf), &a), 0);
    assert(a.af == AF_INET && a.port == 5060);
    assert(a.transport == USIPY_SIP_TM_TRANSPORT_UDP);
    assert(str_is(&a.host, "192.0.2.1") && a.host.s.ro == hbuf);
    ASSERT_CALL_EQ(usipy_sip_tm_addr_to_sockaddr(&a, &ss, &slen), 0);
    assert(slen == sizeof(sin) && memcmp(&ss, &sin, sizeof(sin)) == 0);

    assert(inet_pton(AF_INET6, "2001:db8::1", &sin6.sin6_addr) == 1);
    ASSERT_CALL_EQ(usipy_sip_tm_addr_from_sockaddr((const struct sockaddr *)&sin6,
      sizeof(sin6), USIPY_SIP_TM_TRANSPORT_UDP, hbuf, sizeof(hbuf), &a), 0);
    assert(a.af == AF_INET6 && a.port == 5070);
    assert(str_is(&a.host, "2001:db8::1"));
    ASSERT_CALL_EQ(usipy_sip_tm_addr_to_sockaddr(&a, &ss, &slen), 0);
    assert(slen == sizeof(sin6) && memcmp(&ss, &sin6, sizeof(sin6)) == 0);

    /* Short of its family's, or of none of the two */
    errno = 0;
    ASSERT_CALL_EQ(usipy_sip_tm_addr_from_sockaddr((const struct sockaddr *)&sin6,
      sizeof(sin), USIPY_SIP_TM_TRANSPORT_UDP, hbuf, sizeof(hbuf), &a), -1);
    assert(errno == EINVAL);
    errno = 0;
    ASSERT_CALL_EQ(usipy_sip_tm_addr_from_sockaddr((const struct sockaddr *)&sunx,
      sizeof(sunx), USIPY_SIP_TM_TRANSPORT_UDP, hbuf, sizeof(hbuf), &a), -1);
    assert(errno == EAFNOSUPPORT);

    /* Numeric hosts of the af only, without brackets */
    a = (struct usipy_sip_tm_addr){.af = AF_INET6, .port = 5060,
      .transport = USIPY_SIP_TM_TRANSPORT_UDP, .host = USIPY_2STR("[::1]")};
    ASSERT_CALL_EQ(usipy_sip_tm_addr_to_sockaddr(&a, &ss, &slen), -1);
    a.host = (struct usipy_str)USIPY_2STR("192.0.2.1");
    ASSERT_CALL_EQ(usipy_sip_tm_addr_to_sockaddr(&a, &ss, &slen), -1);
    a.af = AF_INET;
    a.host = (struct usipy_str)USIPY_2STR("registrar.example.test");
    ASSERT_CALL_EQ(usipy_sip_tm_addr_to_sockaddr(&a, &ss, &slen), -1);
    a.host = (struct usipy_str)USIPY_2STR(
      "0000000000000000000000000000000000000000000000000192.0.2.1");
    errno = 0;
    ASSERT_CALL_EQ(usipy_sip_tm_addr_to_sockaddr(&a, &ss, &slen), -1);
    assert(errno == EINVAL);
}

#define REG_NBINDINGS 4

/* A registrar on a TM, the requests handed it and its responses kept */
struct reg_fixture {
    int sock;
    struct usipy_sip_tm *tm;
    struct usipy_sip_tm_callbacks tm_cbs;
    struct usipy_sip_registrar reg;
    struct usipy_sip_registrar_callbacks cbs;
    struct usipy_sip_registrar_binding bindings[REG_NBINDINGS];
    size_t nbound;
    size_t nunbound;
    uint64_t now_ms;
    const char *aor;            /* of the request being handled */
    size_t tx_index;
    int handle_rval;
    size_t nhandles;
    int send_fail;
    size_t nsent;
    char resp[4096];
    size_t resp_len;
};

static void
reg_bound(void *arg, const struct usipy_sip_registrar_binding *bp)
{
    struct reg_fixture *fp = arg;

    assert(bp->valid);
    fp->nbound++;
}

static void
reg_unbound(void *arg, const struct usipy_sip_registrar_binding *bp)
{
    struct reg_fixture *fp = arg;

    assert(bp->valid);
    fp->nunbound++;
}

static void
reg_incoming_request(void *arg, const struct usipy_sip_tm_handle_incoming_in *hin,
  const struct usipy_msg *msg)
{
    struct reg_fixture *fp = arg;

    fp->nhandles++;
    fp->handle_rval = usipy_sip_registrar_handle(&fp->reg, fp->tm, hin, msg,
      &fp->tx_index);
}

static size_t
reg_nbindings(const struct reg_fixture *fp, const char *aor)
{
    const struct usipy_str aor_s = {.s.ro = aor, .l = strlen(aor)};
    const struct usipy_sip_registrar_binding *bp = NULL;
    size_t n = 0;

    while ((bp = usipy_sip_registrar_find(&fp->reg, &aor_s, bp)) != NULL) {
        n++;
    }
    return (n);
}

/*
 * A 200 goes out with the table as it says: as many Contacts in it as the
 * address of record has bindings already.
 */
static int
reg_send_to(void *arg, size_t tx_index, const struct usipy_sip_tm_tx *txp,
  const struct usipy_sip_tm_outbound *outp)
{
    struct reg_fixture *fp = arg;
    static const char ok[] = "SIP/2.0 200 ";

    (void)txp;
    if (fp->send_fail)
        return (-1);
    assert(tx_index == fp->tx_index);
    assert(outp->raw.l < sizeof(fp->resp));
    memcpy(fp->resp, outp->raw.s.ro, outp->raw.l);
    fp->resp_len = outp->raw.l;
    fp->nsent++;
    if (fp->resp_len >= sizeof(ok) - 1 && memcmp(fp->resp, ok, sizeof(ok) - 1) == 0) {
        assert(raw_count(fp->resp, fp->resp_len, "\r\nContact: ") ==
          reg_nbindings(fp, fp->aor));
    }
    return (0);
}

static void
reg_fixture_init(struct reg_fixture *fp, size_t nbindings)
{
    struct usipy_sip_tm_ctor_params tm_ctorp = {0};
    struct sockaddr_in sin = {.sin_family = AF_INET};

    assert(nbindings <= REG_NBINDINGS);
    memset(fp, '\0', sizeof(*fp));
    fp->sock = socket(AF_INET, SOCK_DGRAM, 0);
    assert(fp->sock >= 0);
    assert(inet_pton(AF_INET, "127.0.0.1", &sin.sin_addr) == 1);
    assert(bind(fp->sock, (const struct sockaddr *)&sin, sizeof(sin)) == 0);
    fp->tm_cbs = (struct usipy_sip_tm_callbacks){.arg = fp,
      .incoming_request = reg_incoming_request};
    tm_ctorp.sock = fp->sock;
    tm_ctorp.transport = USIPY_SIP_TM_TRANSPORT_UDP;
    tm_ctorp.max_transactions = 4;
    tm_ctorp.callbacks = &fp->tm_cbs;
    fp->tm = usipy_sip_tm_ctor(&tm_ctorp);
    assert(fp->tm != NULL);
    fp->cbs = (struct usipy_sip_registrar_callbacks){.arg = fp,
      .bound = reg_bound, .unbound = reg_unbound};
    fp->reg = (struct usipy_sip_registrar){.bindings = fp->bindings,
      .nbindings = nbindings, .callbacks = &fp->cbs};
    fp->now_ms = 1000;
}

static void
reg_fixture_fini(struct reg_fixture *fp)
{

    usipy_sip_tm_dtor(fp->tm);
    close(fp->sock);
}

/*
 * A REGISTER to the registrar and run: the status of its one response,
 * which is to be of its own transaction.
 */
static unsigned int
reg_request(struct reg_fixture *fp, const char *branch, const char *user,
  const char *call_id, unsigned int cseq, const char *hdrs)
{
    static const struct usipy_sip_tm_timer_policy timers = {.t1_ms = 500};
    const struct usipy_sip_tm_addr peer = {.af = AF_INET, .port = 5060,
      .transport = USIPY_SIP_TM_TRANSPORT_UDP, .host = USIPY_2STR("198.51.100.10")};
    const struct usipy_sip_tm_addr local = {.af = AF_INET, .port = 5060,
      .transport = USIPY_SIP_TM_TRANSPORT_UDP, .host = USIPY_2STR("192.0.2.55")};
    struct usipy_sip_tm_handle_incoming_in hin = {.tm = fp->tm, .timers = &timers,
      .peer = &peer, .local = &local, .now_ms = fp->now_ms};
    struct usipy_sip_tm_handle_incoming_out hout;
    struct usipy_sip_tm_run_in rin = {.now_ms = fp->now_ms, .tm = fp->tm,
      .send_to = reg_send_to, .send_to_arg = fp};
    struct usipy_sip_tm_run_out rout;
    const size_t nsent = fp->nsent;
    char buf[4608], via[128];
    unsigned int code;

    hin.len = build_register(buf, sizeof(buf), branch, user, call_id, cseq, hdrs);
    hin.buf = buf;
    fp->aor = user;
    fp->tx_index = USIPY_SIP_TM_TX_INDEX_NONE;
    fp->handle_rval = -1;
    ASSERT_CALL_EQ(usipy_sip_tm_handle_incoming(&hin, &hout), USIPY_SIP_TM_OK);
    assert(fp->handle_rval == USIPY_SIP_TM_OK);
    assert(usipy_sip_tm_get_transaction(fp->tm, fp->tx_index) != NULL);
    ASSERT_CALL_EQ(usipy_sip_tm_run(&rin, &rout), USIPY_SIP_TM_OK);
    assert(fp->nsent == nsent + 1);
    assert(sscanf(fp->resp, "SIP/2.0 %u ", &code) == 1);
    snprintf(via, sizeof(via), ";branch=z9hG4bK-%s\r\n", branch);
    assert(raw_has(fp->resp, fp->resp_len, via));
    assert(usipy_sip_tm_get_transaction(fp->tm, fp->tx_index)->
      role_data.uas.last_status_code == code);
    usipy_sip_tm_reap_terminated(fp->tm);
    return (code);
}

static int
reg_resp_has(const struct reg_fixture *fp, const char *s)
{

    return (raw_has(fp->resp, fp->resp_len, s));
}

/* Bind, query, refresh, out of order, remove */
static void
test_registrar_bind(void)
{
    const struct usipy_str alice = USIPY_2STR("alice");
    const struct usipy_sip_registrar_binding *bp;
    struct reg_fixture f;
    struct usipy_sip_tm_addr target;
    struct sockaddr_storage ss;
    socklen_t slen;

    reg_fixture_init(&f, REG_NBINDINGS);
    assert(reg_request(&f, "b1", "alice", "c1", 1,
      "Contact: <sip:alice@192.0.2.10:5062>;expires=600\r\n") == 200);
    assert(reg_resp_has(&f, "\r\nContact: <sip:alice@192.0.2.10:5062>;expires=600\r\n"));
    assert(f.nbound == 1 && f.nunbound == 0);
    bp = usipy_sip_registrar_find(&f.reg, &alice, NULL);
    assert(bp != NULL && usipy_sip_registrar_find(&f.reg, &alice, bp) == NULL);
    assert(bp->target.af == AF_INET && bp->target.port == 5062);
    assert(bp->target.host_len == strlen("192.0.2.10") &&
      memcmp(bp->target.host, "192.0.2.10", bp->target.host_len) == 0);
    assert(bp->expires_at_ms == 1000 + 600 * 1000);
    ASSERT_CALL_EQ(usipy_sip_registrar_binding_target(bp, &target), 0);
    ASSERT_CALL_EQ(usipy_sip_tm_addr_to_sockaddr(&target, &ss, &slen), 0);
    assert(ss.ss_family == AF_INET && slen == sizeof(struct sockaddr_in));

    /* A query: the binding, what's left of its expires */
    f.now_ms += 100 * 1000;
    assert(reg_request(&f, "b2", "alice", "c1", 2, "") == 200);
    assert(reg_resp_has(&f, "\r\nContact: <sip:alice@192.0.2.10:5062>;expires=500\r\n"));
    assert(f.nbound == 1);

    /* A refresh, of the Expires header's, and q */
    assert(reg_request(&f, "b3", "alice", "c1", 3,
      "Contact: <sip:alice@192.0.2.10:5062>;q=0.5\r\nExpires: 120\r\n") == 200);
    assert(reg_resp_has(&f, "\r\nContact: <sip:alice@192.0.2.10:5062>;expires=120;q=0.500\r\n"));
    assert(f.nbound == 2 && reg_nbindings(&f, "alice") == 1);

    /* Of the same Call-ID and no higher a CSeq: 400, nothing changed */
    assert(reg_request(&f, "b4", "alice", "c1", 3,
      "Contact: <sip:alice@192.0.2.10:5062>;expires=0\r\n") == 400);
    assert(f.nunbound == 0 && reg_nbindings(&f, "alice") == 1);

    /* expires 0: removed */
    assert(reg_request(&f, "b5", "alice", "c1", 4,
      "Contact: <sip:alice@192.0.2.10:5062>;expires=0\r\n") == 200);
    assert(!reg_resp_has(&f, "Contact:"));
    assert(f.nunbound == 1 && reg_nbindings(&f, "alice") == 0);
    reg_fixture_fini(&f);
}

/* No room: 500 on the REGISTER's own transaction, and the table as it was */
static void
test_registrar_full(void)
{
    struct usipy_sip_registrar_binding before[REG_NBINDINGS];
    struct reg_fixture f;

    reg_fixture_init(&f, 2);
    assert(reg_request(&f, "f1", "alice", "c1", 1,
      "Contact: <sip:alice@192.0.2.10>, <sip:alice@192.0.2.11>\r\n") == 200);
    assert(f.nbound == 2);
    memcpy(before, f.bindings, sizeof(before));
    assert(reg_request(&f, "f2", "bob", "c2", 1,
      "Contact: <sip:bob@192.0.2.20>\r\n") == 500);
    assert(f.nbound == 2 && f.nunbound == 0);
    assert(memcmp(before, f.bindings, sizeof(before)) == 0);
    /* A REGISTER that adds one and removes another fits, in that order too */
    assert(reg_request(&f, "f3", "alice", "c1", 2,
      "Contact: <sip:alice@192.0.2.12>, <sip:alice@192.0.2.10>;expires=0\r\n") == 200);
    assert(f.nbound == 3 && f.nunbound == 1 && reg_nbindings(&f, "alice") == 2);
    assert(reg_resp_has(&f, "<sip:alice@192.0.2.12>"));
    assert(reg_resp_has(&f, "<sip:alice@192.0.2.11>"));
    assert(!reg_resp_has(&f, "<sip:alice@192.0.2.10>"));
    reg_fixture_fini(&f);
}

/* A Via of which the 500 fits a transaction's 4 KiB scratch and the 200 doesn't */
#define NOSPC_PAD 1500

/*
 * A 200 too big for the transaction: 500 on the REGISTER's own transaction,
 * and the table as it was
 */
static void
test_registrar_ok_nospc(void)
{
    struct usipy_sip_registrar_binding before[REG_NBINDINGS];
    struct reg_fixture f;
    char hdrs[2048], pad[NOSPC_PAD + 1];
    size_t off = 0;
    int n;

    reg_fixture_init(&f, REG_NBINDINGS);
    memset(pad, 'p', sizeof(pad) - 1);
    pad[sizeof(pad) - 1] = '\0';
    /* Bindings of long URIs, each in the 200 */
    for (unsigned int i = 0; i < REG_NBINDINGS - 1; i++) {
        n = snprintf(hdrs + off, sizeof(hdrs) - off,
          "Contact: <sip:alice@192.0.2.%u;x=%.100s>\r\n", 10 + i, pad);
        assert(n > 0 && (size_t)n < sizeof(hdrs) - off);
        off += n;
    }
    assert(reg_request(&f, "n1", "alice", "c1", 1, hdrs) == 200);
    memcpy(before, f.bindings, sizeof(before));
    /* And a long Via, which the 200 and the 500 both have */
    n = snprintf(hdrs, sizeof(hdrs),
      "Via: SIP/2.0/UDP 192.0.2.1;branch=z9hG4bK-pad;x=%s\r\n"
      "Contact: <sip:alice@192.0.2.20;x=%.100s>\r\n", pad, pad);
    assert(n > 0 && (size_t)n < sizeof(hdrs));
    assert(reg_request(&f, "n2", "alice", "c1", 2, hdrs) == 500);
    assert(f.nbound == REG_NBINDINGS - 1 && f.nunbound == 0);
    assert(memcmp(before, f.bindings, sizeof(before)) == 0);
    reg_fixture_fini(&f);
}

/* Contact: * with Expires: 0 removes them all; without it, 400 */
static void
test_registrar_wildcard(void)
{
    struct reg_fixture f;

    reg_fixture_init(&f, REG_NBINDINGS);
    assert(reg_request(&f, "w1", "alice", "c1", 1,
      "Contact: <sip:alice@192.0.2.10>, <sip:alice@192.0.2.11>\r\n") == 200);
    assert(reg_request(&f, "w2", "bob", "c2", 1, "Contact: <sip:bob@192.0.2.20>\r\n") == 200);
    assert(reg_request(&f, "w3", "alice", "c3", 1, "Contact: *\r\n") == 400);
    assert(reg_nbindings(&f, "alice") == 2 && f.nunbound == 0);
    /* Of the same Call-ID and no higher a CSeq: 400 */
    assert(reg_request(&f, "w4", "alice", "c1", 1, "Contact: *\r\nExpires: 0\r\n") == 400);
    assert(reg_nbindings(&f, "alice") == 2 && f.nunbound == 0);
    assert(reg_request(&f, "w5", "alice", "c3", 1, "Contact: *\r\nExpires: 0\r\n") == 200);
    assert(!reg_resp_has(&f, "Contact:"));
    assert(reg_nbindings(&f, "alice") == 0 && f.nunbound == 2);
    assert(reg_nbindings(&f, "bob") == 1);
    reg_fixture_fini(&f);
}

/*
 * With replace, a REGISTER that binds a Contact removes the other bindings
 * of its address of record, held to the order of their Call-ID's CSeq,
 * and its Contacts can take their slots; one that binds none (a query, an
 * expires of 0) leaves them
 */
static void
test_registrar_replace(void)
{
    const struct usipy_str alice = USIPY_2STR("alice");
    const struct usipy_sip_registrar_binding *bp;
    struct reg_fixture f;

    reg_fixture_init(&f, 3);
    f.reg.replace = true;
    assert(reg_request(&f, "r1", "alice", "c1", 1,
      "Contact: <sip:alice@192.0.2.10:5062>, <sip:alice@192.0.2.11>\r\n") == 200);
    assert(reg_nbindings(&f, "alice") == 2 && f.nbound == 2);
    assert(reg_request(&f, "r2", "bob", "c2", 1, "Contact: <sip:bob@192.0.2.20>\r\n") == 200);
    /* Another UA of alice's, the table full: its Contact, and only it */
    assert(reg_request(&f, "r3", "alice", "c3", 1,
      "Contact: <sip:alice@192.0.2.12:5070>;expires=300\r\n") == 200);
    assert(reg_resp_has(&f, "\r\nContact: <sip:alice@192.0.2.12:5070>;expires=300\r\n"));
    assert(raw_count(f.resp, f.resp_len, "\r\nContact: ") == 1);
    assert(f.nunbound == 2 && f.nbound == 4);
    bp = usipy_sip_registrar_find(&f.reg, &alice, NULL);
    assert(bp != NULL && usipy_sip_registrar_find(&f.reg, &alice, bp) == NULL);
    assert(bp->target.port == 5070);
    assert(reg_nbindings(&f, "bob") == 1);
    /* Of the binding's Call-ID and no higher a CSeq: 400, nothing changed */
    assert(reg_request(&f, "r4", "alice", "c3", 1, "Contact: <sip:alice@192.0.2.13>\r\n") == 400);
    assert(reg_nbindings(&f, "alice") == 1 && f.nunbound == 2 && f.nbound == 4);
    /* Its refresh: updated, nothing removed */
    assert(reg_request(&f, "r5", "alice", "c3", 2,
      "Contact: <sip:alice@192.0.2.12:5070>;expires=300\r\n") == 200);
    assert(reg_nbindings(&f, "alice") == 1 && f.nunbound == 2 && f.nbound == 5);
    /* A query, an expires of 0 of a Contact not bound: nothing removed */
    assert(reg_request(&f, "r6", "alice", "c1", 2, "") == 200);
    assert(reg_resp_has(&f, "\r\nContact: <sip:alice@192.0.2.12:5070>;expires=300\r\n"));
    assert(reg_request(&f, "r7", "alice", "c1", 3,
      "Contact: <sip:alice@192.0.2.10:5062>;expires=0\r\n") == 200);
    assert(reg_nbindings(&f, "alice") == 1 && f.nunbound == 2);
    /* The first UA back: the other's removed */
    assert(reg_request(&f, "r8", "alice", "c1", 4, "Contact: <sip:alice@192.0.2.10:5062>\r\n") == 200);
    bp = usipy_sip_registrar_find(&f.reg, &alice, NULL);
    assert(bp != NULL && usipy_sip_registrar_find(&f.reg, &alice, bp) == NULL);
    assert(bp->target.port == 5062 && f.nunbound == 3 && f.nbound == 6);
    assert(reg_nbindings(&f, "bob") == 1);
    /* Without replace: added to */
    f.reg.replace = false;
    assert(reg_request(&f, "r9", "alice", "c3", 3, "Contact: <sip:alice@192.0.2.12:5070>\r\n") == 200);
    assert(reg_nbindings(&f, "alice") == 2 && f.nunbound == 3 && f.nbound == 7);
    /*
     * One REGISTER of an expires of 0 of one Contact and a new Contact:
     * that one removed, the new one bound, the other UA's replaced
     */
    f.reg.replace = true;
    assert(reg_request(&f, "r10", "alice", "c1", 5,
      "Contact: <sip:alice@192.0.2.10:5062>;expires=0, <sip:alice@192.0.2.14:5074>\r\n") == 200);
    assert(raw_count(f.resp, f.resp_len, "\r\nContact: ") == 1);
    bp = usipy_sip_registrar_find(&f.reg, &alice, NULL);
    assert(bp != NULL && usipy_sip_registrar_find(&f.reg, &alice, bp) == NULL);
    assert(bp->target.port == 5074 && f.nunbound == 5 && f.nbound == 8);
    /* "*" with replace: as without, all of them removed, no other's */
    assert(reg_request(&f, "r11", "alice", "c1", 6, "Contact: *\r\nExpires: 0\r\n") == 200);
    assert(reg_nbindings(&f, "alice") == 0 && f.nunbound == 6 && f.nbound == 8);
    assert(reg_nbindings(&f, "bob") == 1);
    reg_fixture_fini(&f);
}

/*
 * A Contact's expires under min_expires: the 423 of its Min-Expires;
 * an Expires of 0's not under it
 */
static void
test_registrar_min_expires(void)
{
    struct reg_fixture f;

    reg_fixture_init(&f, REG_NBINDINGS);
    f.reg.min_expires = 60;
    assert(reg_request(&f, "m1", "alice", "c1", 1,
      "Contact: <sip:alice@192.0.2.10>;expires=30\r\n") == 423);
    assert(reg_resp_has(&f, "\r\nMin-Expires: 60\r\n"));
    assert(reg_nbindings(&f, "alice") == 0 && f.nbound == 0);
    assert(reg_request(&f, "m2", "alice", "c1", 2,
      "Contact: <sip:alice@192.0.2.10>;expires=300\r\n") == 200);
    assert(reg_nbindings(&f, "alice") == 1);
    assert(reg_request(&f, "m3", "alice", "c1", 3,
      "Contact: <sip:alice@192.0.2.10>;expires=0\r\n") == 200);
    assert(reg_nbindings(&f, "alice") == 0);
    reg_fixture_fini(&f);
}

/* A Contact whose URI's host is empty: 400, nothing bound */
static void
test_registrar_empty_host(void)
{
    struct reg_fixture f;

    reg_fixture_init(&f, REG_NBINDINGS);
    assert(reg_request(&f, "e1", "alice", "c1", 1,
      "Contact: <sip:alice@:5060>\r\n") == 400);
    assert(reg_nbindings(&f, "alice") == 0 && f.nbound == 0);
    reg_fixture_fini(&f);
}

/*
 * The 200 built, the bindings committed, the send fails: the retransmission
 * gets the cached 200, the table as it is
 */
static void
test_registrar_send_fail(void)
{
    static const struct usipy_sip_tm_timer_policy timers = {.t1_ms = 500};
    const struct usipy_sip_tm_addr peer = {.af = AF_INET, .port = 5060,
      .transport = USIPY_SIP_TM_TRANSPORT_UDP, .host = USIPY_2STR("198.51.100.10")};
    const struct usipy_sip_tm_addr local = {.af = AF_INET, .port = 5060,
      .transport = USIPY_SIP_TM_TRANSPORT_UDP, .host = USIPY_2STR("192.0.2.55")};
    struct usipy_sip_tm_handle_incoming_in hin = {.timers = &timers,
      .peer = &peer, .local = &local};
    struct usipy_sip_tm_handle_incoming_out hout;
    struct usipy_sip_tm_run_in rin = {.send_to = reg_send_to};
    struct usipy_sip_tm_run_out rout;
    char buf[4608];
    struct reg_fixture f;

    reg_fixture_init(&f, REG_NBINDINGS);
    f.aor = "alice";
    f.send_fail = 1;
    hin.tm = f.tm;
    rin.tm = f.tm;
    rin.send_to_arg = &f;
    rin.now_ms = hin.now_ms = f.now_ms;
    hin.len = build_register(buf, sizeof(buf), "s1", "alice", "c1", 1,
      "Contact: <sip:alice@192.0.2.10:5062>;expires=600\r\n");
    hin.buf = buf;
    ASSERT_CALL_EQ(usipy_sip_tm_handle_incoming(&hin, &hout), USIPY_SIP_TM_OK);
    assert(f.handle_rval == USIPY_SIP_TM_OK && f.nhandles == 1);
    /* The 200's built, the bindings committed, before anything's sent */
    assert(f.nbound == 1 && reg_nbindings(&f, "alice") == 1);
    ASSERT_CALL_EQ(usipy_sip_tm_run(&rin, &rout), -1);
    assert(f.nsent == 0);
    /* The retransmission: the cached 200, the table as it is */
    f.send_fail = 0;
    f.now_ms += 500;
    rin.now_ms = hin.now_ms = f.now_ms;
    ASSERT_CALL_EQ(usipy_sip_tm_handle_incoming(&hin, &hout), USIPY_SIP_TM_OK);
    assert(f.nhandles == 1);
    ASSERT_CALL_EQ(usipy_sip_tm_run(&rin, &rout), USIPY_SIP_TM_OK);
    assert(f.nsent == 1 && f.nbound == 1 && reg_nbindings(&f, "alice") == 1);
    assert(strncmp(f.resp, "SIP/2.0 200", sizeof("SIP/2.0 200") - 1) == 0);
    reg_fixture_fini(&f);
}

/* An IPv6 Contact; a bracketed host that is not IPv6; a name */
static void
test_registrar_ipv6(void)
{
    const struct usipy_str alice = USIPY_2STR("alice");
    const struct usipy_sip_registrar_binding *bp;
    struct usipy_sip_tm_addr target;
    struct sockaddr_storage ss;
    struct sockaddr_in6 sin6;
    socklen_t slen;
    struct reg_fixture f;

    reg_fixture_init(&f, REG_NBINDINGS);
    assert(reg_request(&f, "v1", "alice", "c1", 1,
      "Contact: <sip:alice@[2001:db8::1]:5070>;expires=60\r\n") == 200);
    assert(reg_resp_has(&f, "\r\nContact: <sip:alice@[2001:db8::1]:5070>;expires=60\r\n"));
    bp = usipy_sip_registrar_find(&f.reg, &alice, NULL);
    assert(bp != NULL && bp->target.af == AF_INET6 && bp->target.port == 5070);
    assert(bp->target.host_len == strlen("2001:db8::1") &&
      memcmp(bp->target.host, "2001:db8::1", bp->target.host_len) == 0);
    ASSERT_CALL_EQ(usipy_sip_registrar_binding_target(bp, &target), 0);
    ASSERT_CALL_EQ(usipy_sip_tm_addr_to_sockaddr(&target, &ss, &slen), 0);
    assert(slen == sizeof(sin6));
    memcpy(&sin6, &ss, sizeof(sin6));
    assert(sin6.sin6_family == AF_INET6 && ntohs(sin6.sin6_port) == 5070);

    assert(reg_request(&f, "v2", "alice", "c1", 2,
      "Contact: <sip:alice@[192.0.2.1]>\r\n") == 400);
    assert(reg_nbindings(&f, "alice") == 1);

    /*
     * A name: bound, no host, no address to send to (the registrar doesn't
     * resolve), the name left in the Contact; one longer than a numeric
     * host's buffer too
     */
    assert(reg_request(&f, "v3", "alice", "c1", 3,
      "Contact: <sip:alice@ua.example.test>\r\n") == 200);
    assert(reg_nbindings(&f, "alice") == 2);
    bp = usipy_sip_registrar_find(&f.reg, &alice, bp);
    assert(bp != NULL && bp->target.af == AF_UNSPEC && bp->target.host_len == 0);
    assert(bp->contact_len == strlen("sip:alice@ua.example.test") &&
      memcmp(bp->contact, "sip:alice@ua.example.test", bp->contact_len) == 0);
    ASSERT_CALL_EQ(usipy_sip_registrar_binding_target(bp, &target), -1);
    assert(reg_request(&f, "v4", "alice", "c1", 4, "Contact: "
      "<sip:alice@a-host-name-longer-than-a-numeric-one.example.test:5080>\r\n") == 200);
    assert(reg_nbindings(&f, "alice") == 3);
    bp = usipy_sip_registrar_find(&f.reg, &alice, bp);
    assert(bp != NULL && bp->target.af == AF_UNSPEC && bp->target.host_len == 0);
    assert(bp->target.port == 5080);
    ASSERT_CALL_EQ(usipy_sip_registrar_binding_target(bp, &target), -1);
    reg_fixture_fini(&f);
}

/*
 * A binding's target is its own: its address good after the REGISTER's
 * handle() returned and another one reused its stack (ASan's
 * detect_stack_use_after_return)
 */
static void
test_registrar_target_owned(void)
{
    const struct usipy_str alice = USIPY_2STR("alice");
    const struct usipy_str carol = USIPY_2STR("carol");
    const struct usipy_sip_registrar_binding *bp;
    struct usipy_sip_tm_addr target;
    struct sockaddr_storage ss;
    struct sockaddr_in sin;
    socklen_t slen;
    struct reg_fixture f;

    reg_fixture_init(&f, REG_NBINDINGS);
    assert(reg_request(&f, "o1", "alice", "c1", 1,
      "Contact: <sip:alice@192.0.2.10:5062>\r\n") == 200);
    /* Same depth, same length of host: a dead frame reused, if pointed into */
    assert(reg_request(&f, "o2", "bob", "c2", 1,
      "Contact: <sip:bob@198.51.100.7:5064>\r\n") == 200);
    assert(reg_request(&f, "o3", "carol", "c3", 1,
      "Contact: <sip:carol@[2001:db8::3]>\r\n") == 200);
    bp = usipy_sip_registrar_find(&f.reg, &alice, NULL);
    assert(bp != NULL);
    ASSERT_CALL_EQ(usipy_sip_registrar_binding_target(bp, &target), 0);
    assert(target.af == AF_INET && target.port == 5062);
    assert(target.host.s.ro >= (const char *)bp &&
      target.host.s.ro + target.host.l <= (const char *)(bp + 1));
    assert(target.host.l == strlen("192.0.2.10") &&
      memcmp(target.host.s.ro, "192.0.2.10", target.host.l) == 0);
    ASSERT_CALL_EQ(usipy_sip_tm_addr_to_sockaddr(&target, &ss, &slen), 0);
    assert(slen == sizeof(sin));
    memcpy(&sin, &ss, sizeof(sin));
    assert(sin.sin_family == AF_INET && ntohs(sin.sin_port) == 5062 &&
      ntohl(sin.sin_addr.s_addr) == 0xc000020a);
    /* No port in the URI: 5060 */
    bp = usipy_sip_registrar_find(&f.reg, &carol, NULL);
    assert(bp != NULL);
    ASSERT_CALL_EQ(usipy_sip_registrar_binding_target(bp, &target), 0);
    assert(target.af == AF_INET6 && target.port == 5060);
    assert(target.host.l == strlen("2001:db8::3") &&
      memcmp(target.host.s.ro, "2001:db8::3", target.host.l) == 0);
    reg_fixture_fini(&f);
}

/* Bindings expire: reaped then, and before each REGISTER is handled */
static void
test_registrar_reap(void)
{
    struct reg_fixture f;

    reg_fixture_init(&f, REG_NBINDINGS);
    assert(reg_request(&f, "r1", "alice", "c1", 1,
      "Contact: <sip:alice@192.0.2.10>;expires=60\r\n") == 200);
    assert(reg_request(&f, "r2", "bob", "c2", 1,
      "Contact: <sip:bob@192.0.2.20>;expires=120\r\n") == 200);
    assert(usipy_sip_registrar_reap(&f.reg, 1000 + 60 * 1000 - 1) == 0);
    assert(usipy_sip_registrar_reap(&f.reg, 1000 + 60 * 1000) == 1);
    assert(f.nunbound == 1 && reg_nbindings(&f, "alice") == 0);
    f.now_ms = 1000 + 120 * 1000;
    assert(reg_request(&f, "r3", "bob", "c2", 2, "") == 200);
    assert(!reg_resp_has(&f, "Contact:"));
    assert(f.nunbound == 2 && reg_nbindings(&f, "bob") == 0);
    reg_fixture_fini(&f);
}

/* only_user, no user, max_expires */
static void
test_registrar_policy(void)
{
    const struct usipy_str alice = USIPY_2STR("alice");
    struct reg_fixture f;

    reg_fixture_init(&f, REG_NBINDINGS);
    f.reg.only_user = &alice;
    f.reg.max_expires = 300;
    assert(reg_request(&f, "o1", "bob", "c1", 1, "Contact: <sip:bob@192.0.2.20>\r\n") == 403);
    assert(f.nbound == 0);
    assert(reg_request(&f, "o2", "alice", "c2", 1, "Contact: <sip:alice@192.0.2.10>\r\n") == 200);
    assert(reg_resp_has(&f, "\r\nContact: <sip:alice@192.0.2.10>;expires=300\r\n"));
    f.reg.only_user = NULL;
    assert(reg_request(&f, "o3", "", "c3", 1, "Contact: <sip:192.0.2.30>\r\n") == 404);
    assert(reg_request(&f, "o4", "alice", "c2", 2, "Expires: never\r\n") == 400);
    assert(f.nbound == 1);
    reg_fixture_fini(&f);
}

int
main(void)
{

    test_msg_from_to_uri();
    test_register_req_parse();
    test_register_res_expires_bad_contacts();
    test_tm_addr_sockaddr();
    test_registrar_bind();
    test_registrar_full();
    test_registrar_ok_nospc();
    test_registrar_min_expires();
    test_registrar_empty_host();
    test_registrar_send_fail();
    test_registrar_wildcard();
    test_registrar_replace();
    test_registrar_ipv6();
    test_registrar_target_owned();
    test_registrar_reap();
    test_registrar_policy();
    printf("usipy_test_registrar: all OK\n");
    return (0);
}
