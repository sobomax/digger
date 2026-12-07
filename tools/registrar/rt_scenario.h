/* Digger Reloaded
   Copyright (c) Maksym Sobolyev <sobomax@sippysoft.com> */

#ifndef RT_SCENARIO_H
#define RT_SCENARIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct netsim_sip;
struct netsim_sip_event;

/*
 * The REGISTER scenarios of the NetSim local registrar, the same for both
 * of the tools that run them: registrar_test (over loopback UDP sockets)
 * and fuzz_registrar_smoke (as one framed stream each, through the fuzz
 * harness). A scenario is one registrar (netsim_sip in local registrar
 * mode) and the steps that are taken with it, one after another; a step is
 * virtual time passed, then a REGISTER from one of the peers (or none:
 * only the time), then netsim_sip_run(), and what is expected of it all.
 */

#define RT_PEERS            2
/* The registrar's address, and the peers' as the fuzz streams have them
   (registrar_test's peers are loopback sockets of ports of their own) */
#define RT_REGISTRAR_HOST   "127.0.0.1"
#define RT_REGISTRAR_PORT   5060
#define RT_PEER_HOST        "127.0.0.1"
#define RT_PEER_PORT0       5062
#define RT_S(x)             #x
#define RT_XS(x)            RT_S(x)
/* Peer 0's host:port, as in a Contact */
#define RT_PEER0            RT_PEER_HOST ":" RT_XS(RT_PEER_PORT0)
/* The user a registrar of a scenario with expect_alice takes REGISTERs of */
#define RT_EXPECTED_PEER    "alice"
#define RT_MAX_RESP         4
#define RT_MSG_BUFSIZE      2048
#define RT_HDR_BUFSIZE      512
#define RT_USER_BUFSIZE     64
/* Leave a header out of the REGISTER (rather than the default one) */
#define RT_OMIT             ""

enum rt_binding {
  RT_BINDING_ANY = 0,   /* not looked at */
  RT_BINDING_NONE,      /* the step's user has none */
  RT_BINDING_SET,       /* it has one, as bound_* and remaining_ms have it */
};

/* A number expected, if one is (set) */
struct rt_some {
  bool set;
  unsigned int n;
};

#define RT_SOME(x) ((struct rt_some){.set = true, .n = (x)})

struct rt_step {
  const char *what;
  /* Virtual time passed before the REGISTER (and netsim_sip_run()) */
  uint64_t advance_ms;
  /* The step taken this many times, %u in its strings as 1, 2, ... */
  unsigned int repeat;
  /* The peer it comes from: 0 .. RT_PEERS-1 */
  unsigned int peer;
  /* No REGISTER at all: only the time passes (and netsim_sip_run()) */
  bool tick;
  /* The REGISTER, made of these (see rt_step_render()) */
  const char *user;     /* From/To user, %u for the repeat; the user the
                           step's expectations are of */
  const char *to;       /* the To header's user, NULL: user */
  const char *from;     /* the From header's value, NULL: of user */
  const char *contact;  /* the Contact's, NULL: of user, RT_OMIT: none */
  const char *expires;  /* the Expires header's, NULL: none */
  /* The step whose transaction (Via branch, Call-ID, CSeq) this one's
     REGISTER is a retransmission of, by its index + 1; 0: one of its own */
  unsigned int retransmits;
  const char *raw;      /* the whole message, rather than the above */
  /* Expected: the status codes of the responses (in order), to the peer
     the step's REGISTER is from, or to reply_peer */
  int status[RT_MAX_RESP];
  struct rt_some reply_peer;
  /* The Contact header value of the 200, %u for the repeat */
  const char *ok_contact;
  /* REGISTERED events, for the step's user, and ERROR events of no
     session (a message netsim_sip_handle_packet() fails on); none other */
  unsigned int nregistered;
  unsigned int nerrors;
  /* The step's user's binding after it, and how many there are */
  enum rt_binding binding;
  const char *bound_contact;    /* NULL: sip:USER@RT_PEER_HOST:RT_PEER_PORT0 */
  const char *bound_host;       /* NULL: RT_PEER_HOST */
  uint16_t bound_port;          /* 0: RT_PEER_PORT0 */
  int bound_af;                 /* 0: AF_INET */
  /* The Contact an INVITE to the user goes to (registrar_find()), %u for
     the repeat; NULL: the binding's above, RT_OMIT: none */
  const char *invite_contact;
  uint64_t remaining_ms;        /* till it expires, from after the step */
  struct rt_some nbound;
  /* Not so yet, for this reason: the step's to fail, and is reported
     XFAIL; passing, it fails the scenario (XPASS) */
  const char *xfail;
  /* Not what RFC 3261 has a registrar do, but what this one does, on
     purpose: reported as LIMIT, checked as any other step */
  const char *limit;
};

struct rt_scenario {
  const char *name;
  const char *about;
  /* The registrar's expected peer_user is RT_EXPECTED_PEER */
  bool expect_alice;
  const struct rt_step *steps;
  size_t nsteps;
};

extern const struct rt_scenario rt_scenarios[];
extern const size_t rt_nscenarios;

/* What came of a step (of one repeat of it) */
struct rt_observed {
  unsigned int nresp;
  int status[RT_MAX_RESP];
  unsigned int resp_peer[RT_MAX_RESP];
  char contact[RT_MAX_RESP][RT_HDR_BUFSIZE];
  /* All the responses, other than those taken above (more than
     RT_MAX_RESP, or not SIP responses at all) */
  unsigned int nresp_other;
  unsigned int nregistered;
  char registered_user[RT_USER_BUFSIZE];
  unsigned int nerrors;
  unsigned int nevents_other;
};

enum rt_verdict {
  RT_PASS,
  RT_FAIL,
  RT_XFAIL,
  RT_XPASS,
};

/* The REGISTER of a step (its repeat, 1 ..) into buf; its length, 0 for
   none (a step of time only) */
size_t rt_step_render(const struct rt_scenario *scp, size_t stepi,
  unsigned int rep, char *buf, size_t buflen);
unsigned int rt_step_repeats(const struct rt_step *stp);
void rt_observe_response(struct rt_observed *obsp, const void *buf,
  size_t len, unsigned int peer);
void rt_observe_event(struct rt_observed *obsp,
  const struct netsim_sip_event *evp);
/* Whether the step (its repeat) came out as expected, and if not why */
bool rt_step_check(const struct rt_step *stp, unsigned int rep,
  const struct rt_observed *obsp, const struct netsim_sip *sp,
  uint64_t now_ms, char *why, size_t whylen);
enum rt_verdict rt_step_verdict(const struct rt_step *stp, bool matched);
const char *rt_verdict_name(enum rt_verdict v);

/* The verdicts of a tool's steps so far */
struct rt_totals {
  unsigned int n[RT_XPASS + 1];
  unsigned int nlimit;
};

/* A step's (its repeat's) verdict, to stdout and the totals */
void rt_report(struct rt_totals *totp, const char *scenario, size_t stepi,
  unsigned int rep, const struct rt_step *stp, enum rt_verdict v,
  const char *why);
/* The totals, to stdout; whether they're all good, and ok as well */
bool rt_totals_report(const char *prog, const struct rt_totals *totp,
  bool ok);

#endif
