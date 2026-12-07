/* Digger Reloaded
   Copyright (c) Maksym Sobolyev <sobomax@sippysoft.com> */

#include "netsim_sip_internal.h"

#include <assert.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "rt_scenario.h"

#define STEPS(a) .steps = (a), .nsteps = sizeof(a) / sizeof((a)[0])

/* alice, as she registers in most of the scenarios */
#define ALICE_REGISTERS \
  { \
    .what = "alice registers", \
    .user = "alice", \
    .status = {200}, \
    .ok_contact = "<sip:alice@" RT_PEER0 ">;expires=300", \
    .nregistered = 1, \
    .binding = RT_BINDING_SET, \
    .remaining_ms = 300000, \
    .nbound = RT_SOME(1), \
  }

static const struct rt_step register_steps[] = {
  ALICE_REGISTERS,
  {
    .what = "bob registers from the other peer",
    .peer = 1,
    .user = "bob",
    .contact = "<sip:bob@192.0.2.7:5070;transport=udp>;expires=120",
    .status = {200},
    .ok_contact = "<sip:bob@192.0.2.7:5070;transport=udp>;expires=120",
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .bound_contact = "sip:bob@192.0.2.7:5070;transport=udp",
    .bound_host = "192.0.2.7",
    .bound_port = 5070,
    .remaining_ms = 120000,
    .nbound = RT_SOME(2),
  },
  {
    .what = "carol's Contact with no port: SIP's default one",
    .user = "carol",
    .contact = "<sip:carol@192.0.2.8>;expires=60",
    .status = {200},
    .ok_contact = "<sip:carol@192.0.2.8>;expires=60",
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .bound_contact = "sip:carol@192.0.2.8",
    .bound_host = "192.0.2.8",
    .bound_port = 5060,
    .remaining_ms = 60000,
    .nbound = RT_SOME(3),
  },
};

static const struct rt_step refresh_steps[] = {
  ALICE_REGISTERS,
  {
    .what = "alice refreshes 100 s later, for 600 s, from another port",
    .advance_ms = 100000,
    .user = "alice",
    .contact = "<sip:alice@" RT_PEER_HOST ":5064>;expires=600",
    .status = {200},
    .ok_contact = "<sip:alice@" RT_PEER_HOST ":5064>;expires=600",
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .bound_contact = "sip:alice@" RT_PEER_HOST ":5064",
    .bound_port = 5064,
    .remaining_ms = 600000,
    .nbound = RT_SOME(1),
  },
};

static const struct rt_step unregister_steps[] = {
  ALICE_REGISTERS,
  {
    .what = "alice unregisters (Contact expires=0)",
    .advance_ms = 1000,
    .user = "alice",
    .contact = "<sip:alice@" RT_PEER0 ">;expires=0",
    .status = {200},
    /* The 200 has the bindings there are (RFC 3261 10.3 step 8): none */
    .ok_contact = RT_OMIT,
    .binding = RT_BINDING_NONE,
    .nbound = RT_SOME(0),
  },
  {
    .what = "bob, never registered, unregisters",
    .user = "bob",
    .contact = "<sip:bob@" RT_PEER0 ">;expires=0",
    .status = {200},
    .ok_contact = RT_OMIT,
    .binding = RT_BINDING_NONE,
    .nbound = RT_SOME(0),
  },
};

/* RFC 3261 10.2.1: the expiration interval in the Expires header field
   for each Contact with no expires parameter of its own */
static const struct rt_step expires_header_steps[] = {
  {
    .what = "alice registers, the expires in the Expires header",
    .user = "alice",
    .contact = "<sip:alice@" RT_PEER0 ">",
    .expires = "300",
    .status = {200},
    .ok_contact = "<sip:alice@" RT_PEER0 ">;expires=300",
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .remaining_ms = 300000,
    .nbound = RT_SOME(1),
  },
};

static const struct rt_step expires_header_unregister_steps[] = {
  ALICE_REGISTERS,
  {
    .what = "alice unregisters with Expires: 0, as microsippy's own UAC "
      "does (no expires parameter for 0)",
    .user = "alice",
    .contact = "<sip:alice@" RT_PEER0 ">",
    .expires = "0",
    .status = {200},
    .ok_contact = RT_OMIT,
    .binding = RT_BINDING_NONE,
    .nbound = RT_SOME(0),
  },
};

/* RFC 3261 10.2.2, 10.3 step 6 */
static const struct rt_step wildcard_steps[] = {
  ALICE_REGISTERS,
  {
    .what = "alice removes all her bindings (Contact: *, Expires: 0)",
    .user = "alice",
    .contact = "*",
    .expires = "0",
    .status = {200},
    .binding = RT_BINDING_NONE,
    .nbound = RT_SOME(0),
  },
};

/* RFC 3261 10.2.3, 10.3 step 8: a REGISTER with no Contact asks for the
   bindings there are */
static const struct rt_step query_steps[] = {
  ALICE_REGISTERS,
  {
    .what = "alice asks for her bindings (no Contact)",
    .user = "alice",
    .contact = RT_OMIT,
    .status = {200},
    .ok_contact = "<sip:alice@" RT_PEER0 ">;expires=300",
    .binding = RT_BINDING_SET,
    .remaining_ms = 300000,
    .nbound = RT_SOME(1),
  },
};

static const struct rt_step bad_contact_steps[] = {
  {
    .what = "Contact not a URI",
    .user = "alice",
    .contact = "garbage;expires=300",
    .status = {400},
    .binding = RT_BINDING_NONE,
    .nbound = RT_SOME(0),
  },
  {
    .what = "Contact with no host",
    .user = "alice",
    .contact = "<sip:alice@>;expires=300",
    .status = {400},
    .binding = RT_BINDING_NONE,
    .nbound = RT_SOME(0),
  },
  {
    .what = "Contact with no expires anywhere: the registrar's default, "
      "3600 s (RFC 3261 10.3 step 7)",
    .user = "alice",
    .contact = "<sip:alice@" RT_PEER0 ">",
    .status = {200},
    .ok_contact = "<sip:alice@" RT_PEER0 ">;expires=3600",
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .remaining_ms = 3600000,
    .nbound = RT_SOME(1),
  },
  {
    .what = "Contact's expires over 2^32-1: taken for 2^32-1 (RFC 3261 20.19)",
    .user = "dave",
    .contact = "<sip:dave@" RT_PEER0 ">;expires=4294967296",
    .status = {200},
    .ok_contact = "<sip:dave@" RT_PEER0 ">;expires=4294967295",
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .remaining_ms = 4294967295000ULL,
    .nbound = RT_SOME(2),
  },
  {
    .what = "Contact host name of 64 bytes (NETSIM_SIP_HOST_BUFSIZE): "
      "bound, in place of alice's other one",
    .user = "alice",
    .contact = "<sip:alice@"
      "h123456789012345678901234567890123456789012345678901234567890123"
      ">;expires=300",
    .status = {200},
    .nregistered = 1,
    .binding = RT_BINDING_ANY,
    .nbound = RT_SOME(2),
    .limit = "a name is bound as it is; one longer than NetSim's "
      "NETSIM_SIP_HOST_BUFSIZE is no INVITE target (registrar_peer_target())",
  },
  {
    /* sip:alice@127.0.0.1:5062;x= and 101 more */
    .what = "Contact URI of 128 bytes (USIPY_SIP_REGISTRAR_URI_MAX)",
    .user = "alice",
    .contact = "<sip:alice@" RT_PEER0 ";x="
      "0123456789012345678901234567890123456789012345678901234567890123"
      "4567890123456789012345678901234567890"
      ">;expires=300",
    .status = {200},
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .bound_contact = "sip:alice@" RT_PEER0 ";x="
      "0123456789012345678901234567890123456789012345678901234567890123"
      "4567890123456789012345678901234567890",
    .remaining_ms = 300000,
    .nbound = RT_SOME(2),
  },
  {
    .what = "Contact URI of 129 bytes: 500, not bound",
    .user = "bob",
    .contact = "<sip:bob@" RT_PEER0 ";x="
      "0123456789012345678901234567890123456789012345678901234567890123"
      "4567890123456789012345678901234567890123"
      ">;expires=300",
    .status = {500},
    .binding = RT_BINDING_NONE,
    .nbound = RT_SOME(2),
  },
  {
    .what = "a good one after all that",
    .user = "carol",
    .status = {200},
    .ok_contact = "<sip:carol@" RT_PEER0 ">;expires=300",
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .remaining_ms = 300000,
    .nbound = RT_SOME(3),
  },
};

static const struct rt_step contact_forms_steps[] = {
  {
    .what = "two Contacts: both bound, the first one the INVITEs'",
    .user = "alice",
    .contact = "<sip:alice@192.0.2.1:5070>;expires=300, "
      "<sip:alice@192.0.2.2:5080>;expires=60",
    .status = {200},
    .ok_contact = "<sip:alice@192.0.2.1:5070>;expires=300",
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .bound_contact = "sip:alice@192.0.2.1:5070",
    .bound_host = "192.0.2.1",
    .bound_port = 5070,
    .remaining_ms = 300000,
    .nbound = RT_SOME(2),
    .limit = "an INVITE goes to the user's first binding (in table slot "
      "order) NetSim can send to only, no forking",
  },
  {
    .what = "a Contact of another user's before alice's: both alice's, "
      "in place of the last REGISTER's",
    .user = "alice",
    .contact = "<sip:mallory@192.0.2.3:5070>;expires=30, "
      "<sip:alice@192.0.2.4:5072>;expires=90",
    .status = {200},
    .ok_contact = "<sip:mallory@192.0.2.3:5070>;expires=30",
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .bound_contact = "sip:mallory@192.0.2.3:5070",
    .bound_host = "192.0.2.3",
    .bound_port = 5070,
    .remaining_ms = 30000,
    .nbound = RT_SOME(2),
    .limit = "a Contact's user is not looked at (RFC 3261 10.3 has "
      "none to be the address of record's)",
  },
  {
    .what = "q and other Contact parameters",
    .user = "alice",
    .contact = "\"Alice\" <sip:alice@192.0.2.5:5074>;q=0.5;expires=45;+sip.x",
    .status = {200},
    .ok_contact = "<sip:alice@192.0.2.5:5074>;expires=45;q=0.500",
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .bound_contact = "sip:alice@192.0.2.5:5074",
    .bound_host = "192.0.2.5",
    .bound_port = 5074,
    .remaining_ms = 45000,
    .nbound = RT_SOME(1),
  },
  {
    .what = "an IPv6 Contact: bound as AF_INET6, no brackets, no INVITE "
      "target",
    .user = "bob",
    .contact = "<sip:bob@[2001:db8::5]:5076>;expires=30",
    .status = {200},
    .ok_contact = "<sip:bob@[2001:db8::5]:5076>;expires=30",
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .bound_contact = "sip:bob@[2001:db8::5]:5076",
    .bound_host = "2001:db8::5",
    .bound_af = AF_INET6,
    .bound_port = 5076,
    .remaining_ms = 30000,
    .nbound = RT_SOME(2),
    .invite_contact = RT_OMIT,
    .limit = "NetSim sends over IPv4 only: an IPv6 binding is skipped "
      "for an INVITE",
  },
  {
    .what = "an IPv6 Contact and an IPv4 one: the IPv4 one the INVITEs'",
    .user = "bob",
    .contact = "<sip:bob@[2001:db8::5]:5076>;expires=30, "
      "<sip:bob@192.0.2.6:5080>;expires=30",
    .status = {200},
    .ok_contact = "<sip:bob@[2001:db8::5]:5076>;expires=30",
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .bound_contact = "sip:bob@[2001:db8::5]:5076",
    .bound_host = "2001:db8::5",
    .bound_af = AF_INET6,
    .bound_port = 5076,
    .remaining_ms = 30000,
    .nbound = RT_SOME(3),
    .invite_contact = "sip:bob@192.0.2.6:5080",
  },
  {
    .what = "the IPv6 Contact alone again: the IPv4 one replaced",
    .user = "bob",
    .contact = "<sip:bob@[2001:db8::5]:5076>;expires=30",
    .status = {200},
    .ok_contact = "<sip:bob@[2001:db8::5]:5076>;expires=30",
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .bound_contact = "sip:bob@[2001:db8::5]:5076",
    .bound_host = "2001:db8::5",
    .bound_af = AF_INET6,
    .bound_port = 5076,
    .remaining_ms = 30000,
    .nbound = RT_SOME(2),
    .invite_contact = RT_OMIT,
  },
  {
    .what = "a Contact host name: bound as it is (resolved at the INVITE)",
    .user = "alice",
    .contact = "<sip:alice@pc.example.invalid:5078>;expires=30",
    .status = {200},
    .ok_contact = "<sip:alice@pc.example.invalid:5078>;expires=30",
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .bound_contact = "sip:alice@pc.example.invalid:5078",
    .bound_host = "pc.example.invalid",
    .bound_port = 5078,
    .remaining_ms = 30000,
    .nbound = RT_SOME(2),
    .limit = "a name, not resolved till start_pending_call() "
      "(netsim_sockaddr_resolve_udp(), AF_INET)",
  },
  {
    .what = "the longest expires there is (2^32-1 s): no upper bound",
    .user = "alice",
    .contact = "<sip:alice@" RT_PEER0 ">;expires=4294967295",
    .status = {200},
    .ok_contact = "<sip:alice@" RT_PEER0 ">;expires=4294967295",
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .remaining_ms = 4294967295000ULL,
    .nbound = RT_SOME(2),
    .limit = "no upper bound for expires (RFC 3261 10.3 step 7 lets a "
      "registrar shorten it)",
  },
};

static const struct rt_step bad_from_steps[] = {
  {
    .what = "From with no user: To's bound",
    .user = "alice",
    .from = "<sip:" RT_PEER_HOST ">;tag=f1",
    .status = {200},
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .remaining_ms = 300000,
    .nbound = RT_SOME(1),
  },
  {
    .what = "From not a URI",
    .user = "alice",
    .from = "garbage;tag=f2",
    .status = {400},
    .binding = RT_BINDING_SET,
    .remaining_ms = 300000,
    .nbound = RT_SOME(1),
  },
  {
    .what = "From user of 64 bytes (NETSIM_SIP_USER_BUFSIZE): To's bound",
    .user = "alice",
    .from = "<sip:u12345678901234567890123456789012345678901234567890123456789"
      "0123@" RT_PEER_HOST ">;tag=f3",
    .status = {200},
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .remaining_ms = 300000,
    .nbound = RT_SOME(1),
  },
  {
    .what = "no From at all: not a request to take (no response)",
    .raw = "REGISTER sip:" RT_REGISTRAR_HOST " SIP/2.0\r\n"
      "Via: SIP/2.0/UDP " RT_PEER0 ";branch=z9hG4bK-rt-nofrom\r\n"
      "Max-Forwards: 70\r\n"
      "To: <sip:alice@" RT_PEER_HOST ">\r\n"
      "Call-ID: rt-nofrom\r\n"
      "CSeq: 1 REGISTER\r\n"
      "Contact: <sip:alice@" RT_PEER0 ">;expires=300\r\n"
      "Content-Length: 0\r\n\r\n",
    .user = "alice",
    .nerrors = 1,
    .binding = RT_BINDING_SET,
    .remaining_ms = 300000,
    .nbound = RT_SOME(1),
  },
  {
    .what = "From user (bob) other than To user (alice): To's is bound",
    .user = "alice",
    .from = "<sip:bob@" RT_PEER_HOST ">;tag=f5",
    .contact = "<sip:bob@" RT_PEER0 ">;expires=300",
    .status = {200},
    .ok_contact = "<sip:bob@" RT_PEER0 ">;expires=300",
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .bound_contact = "sip:bob@" RT_PEER0,
    .remaining_ms = 300000,
    .nbound = RT_SOME(1),
    .limit = "no authentication: anyone may bind any address of record "
      "(the To's, RFC 3261 10.3 step 5)",
  },
};

static const struct rt_step table_full_steps[] = {
  {
    .what = "u01 .. u50 register (NETSIM_SIP_MAX_REGISTERED)",
    .repeat = NETSIM_SIP_MAX_REGISTERED,
    .user = "u%02u",
    .status = {200},
    .ok_contact = "<sip:u%02u@" RT_PEER0 ">;expires=300",
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .bound_contact = "sip:u%02u@" RT_PEER0,
    .remaining_ms = 300000,
  },
  {
    .what = "u51, the table full: 500, not bound",
    .user = "u51",
    .status = {500},
    .binding = RT_BINDING_NONE,
    .nbound = RT_SOME(NETSIM_SIP_MAX_REGISTERED),
  },
  {
    .what = "u07 refreshes, the table full",
    .advance_ms = 1000,
    .user = "u07",
    .contact = "<sip:u07@" RT_PEER0 ">;expires=600",
    .status = {200},
    .ok_contact = "<sip:u07@" RT_PEER0 ">;expires=600",
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .bound_contact = "sip:u07@" RT_PEER0,
    .remaining_ms = 600000,
    .nbound = RT_SOME(NETSIM_SIP_MAX_REGISTERED),
  },
  {
    .what = "u01 unregisters",
    .user = "u01",
    .contact = "<sip:u01@" RT_PEER0 ">;expires=0",
    .status = {200},
    .ok_contact = "",   /* none bound: no Contact */
    .binding = RT_BINDING_NONE,
    .nbound = RT_SOME(NETSIM_SIP_MAX_REGISTERED - 1),
  },
  {
    .what = "u51 registers in u01's place",
    .user = "u51",
    .status = {200},
    .ok_contact = "<sip:u51@" RT_PEER0 ">;expires=300",
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .remaining_ms = 300000,
    .nbound = RT_SOME(NETSIM_SIP_MAX_REGISTERED),
  },
};

static const struct rt_step expiry_steps[] = {
  {
    .what = "alice registers for 1 s",
    .user = "alice",
    .contact = "<sip:alice@" RT_PEER0 ">;expires=1",
    .status = {200},
    .ok_contact = "<sip:alice@" RT_PEER0 ">;expires=1",
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .remaining_ms = 1000,
    .nbound = RT_SOME(1),
  },
  {
    .what = "bob registers for 2 s, 10 ms later",
    .advance_ms = 10,
    .user = "bob",
    .contact = "<sip:bob@" RT_PEER0 ">;expires=2",
    .status = {200},
    .ok_contact = "<sip:bob@" RT_PEER0 ">;expires=2",
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .bound_contact = "sip:bob@" RT_PEER0,
    .remaining_ms = 2000,
    .nbound = RT_SOME(2),
  },
  {
    .what = "999 ms after alice's: still bound",
    .tick = true,
    .advance_ms = 989,
    .user = "alice",
    .binding = RT_BINDING_SET,
    .remaining_ms = 1,
    .nbound = RT_SOME(2),
  },
  {
    .what = "1 ms on, netsim_sip_run(): alice's reaped, bob's not",
    .tick = true,
    .advance_ms = 1,
    .user = "alice",
    .binding = RT_BINDING_NONE,
    .nbound = RT_SOME(1),
  },
  {
    .what = "bob refreshes before his expires",
    .advance_ms = 1000,
    .user = "bob",
    .contact = "<sip:bob@" RT_PEER0 ">;expires=2",
    .status = {200},
    .ok_contact = "<sip:bob@" RT_PEER0 ">;expires=2",
    .nregistered = 1,
    .binding = RT_BINDING_SET,
    .bound_contact = "sip:bob@" RT_PEER0,
    .remaining_ms = 2000,
    .nbound = RT_SOME(1),
  },
  {
    .what = "2 s on: bob's reaped",
    .tick = true,
    .advance_ms = 2000,
    .user = "bob",
    .binding = RT_BINDING_NONE,
    .nbound = RT_SOME(0),
  },
};

static const struct rt_step retransmit_steps[] = {
  ALICE_REGISTERS,
  {
    .what = "the same REGISTER again 500 ms later: the same 200, nothing "
      "else",
    .advance_ms = 500,
    .user = "alice",
    .retransmits = 1,
    .status = {200},
    .ok_contact = "<sip:alice@" RT_PEER0 ">;expires=300",
    .binding = RT_BINDING_SET,
    .remaining_ms = 299500,
    .nbound = RT_SOME(1),
  },
  {
    .what = "and again, from the other peer",
    .advance_ms = 500,
    .peer = 1,
    .user = "alice",
    .retransmits = 1,
    .status = {200},
    .reply_peer = RT_SOME(0),
    .ok_contact = "<sip:alice@" RT_PEER0 ">;expires=300",
    .binding = RT_BINDING_SET,
    .remaining_ms = 299000,
    .nbound = RT_SOME(1),
    .limit = "the TM's retransmission goes where the request first came "
      "from (the transaction's peer), not to the new source",
  },
};

static const struct rt_step peer_user_steps[] = {
  {
    .what = "bob, not the expected peer, registers: 403",
    .user = "bob",
    .status = {403},
    .binding = RT_BINDING_NONE,
    .nbound = RT_SOME(0),
  },
  ALICE_REGISTERS,
  {
    .what = "bob unregisters: 403 as well",
    .user = "bob",
    .contact = "<sip:bob@" RT_PEER0 ">;expires=0",
    .status = {403},
    .binding = RT_BINDING_NONE,
    .nbound = RT_SOME(1),
  },
};

static const struct rt_step garbage_steps[] = {
  {
    .what = "not SIP at all",
    .raw = "\x01\x02\x03\x04 hello",
    .user = "alice",
    .binding = RT_BINDING_NONE,
    .nbound = RT_SOME(0),
  },
  {
    .what = "a REGISTER cut short (no CRLFCRLF)",
    .raw = "REGISTER sip:" RT_REGISTRAR_HOST " SIP/2.0\r\n"
      "Via: SIP/2.0/UDP " RT_PEER0 ";branch=z9hG4bK-rt-cut\r\n"
      "From: <sip:alice@" RT_PEER_HOST ">;tag=c\r\n",
    .user = "alice",
    .nerrors = 1,
    .binding = RT_BINDING_NONE,
    .nbound = RT_SOME(0),
  },
  ALICE_REGISTERS,
};

const struct rt_scenario rt_scenarios[] = {
  {"register", "first REGISTERs", false, STEPS(register_steps)},
  {"refresh", "a binding refreshed", false, STEPS(refresh_steps)},
  {"unregister", "Contact expires=0", false, STEPS(unregister_steps)},
  {"expires-header", "Expires header only", false,
    STEPS(expires_header_steps)},
  {"expires-header-unregister", "Expires: 0 with a bare Contact", false,
    STEPS(expires_header_unregister_steps)},
  {"contact-wildcard", "Contact: *", false, STEPS(wildcard_steps)},
  {"contact-missing", "no Contact (query)", false, STEPS(query_steps)},
  {"contact-bad", "missing and garbage Contact parts", false,
    STEPS(bad_contact_steps)},
  {"contact-forms", "multiple Contacts, q, IPv6, longest expires", false,
    STEPS(contact_forms_steps)},
  {"from-bad", "bad From", false, STEPS(bad_from_steps)},
  {"table-full", "more than NETSIM_SIP_MAX_REGISTERED users", false,
    STEPS(table_full_steps)},
  {"expiry", "bindings reaped by netsim_sip_run()", false,
    STEPS(expiry_steps)},
  {"retransmit", "a REGISTER retransmitted", false,
    STEPS(retransmit_steps)},
  {"peer-user", "the registrar's expected peer_user", true,
    STEPS(peer_user_steps)},
  {"garbage", "not REGISTERs at all", false, STEPS(garbage_steps)},
};

const size_t rt_nscenarios = sizeof(rt_scenarios) / sizeof(rt_scenarios[0]);

unsigned int
rt_step_repeats(const struct rt_step *stp)
{

  return (stp->repeat != 0 ? stp->repeat : 1);
}

/* fmt with %u (or a variant of it) as rep, or with none */
static void
rt_fmt(char *buf, size_t buflen, const char *fmt, unsigned int rep)
{
  int blen;

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wformat-nonliteral"
#pragma clang diagnostic ignored "-Wformat-extra-args"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-nonliteral"
#pragma GCC diagnostic ignored "-Wformat-extra-args"
#endif
  blen = snprintf(buf, buflen, fmt, rep);
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
  assert(blen >= 0 && (size_t)blen < buflen);
}

size_t
rt_step_render(const struct rt_scenario *scp, size_t stepi, unsigned int rep,
  char *buf, size_t buflen)
{
  const struct rt_step *stp = &scp->steps[stepi];
  char user[RT_USER_BUFSIZE], from[RT_HDR_BUFSIZE], contact[RT_HDR_BUFSIZE];
  char contact_hdr[RT_HDR_BUFSIZE + 16], expires_hdr[64];
  size_t txstep;
  int blen;

  assert(rep >= 1 && rep <= 99);
  if (stp->raw != NULL) {
    blen = snprintf(buf, buflen, "%s", stp->raw);
    assert(blen >= 0 && (size_t)blen < buflen);
    return ((size_t)blen);
  }
  if (stp->tick)
    return (0);
  assert(stp->user != NULL);
  txstep = stp->retransmits != 0 ? stp->retransmits - 1 : stepi;
  assert(txstep <= stepi);
  /* A retransmission is its step's REGISTER as it was */
  if (txstep != stepi)
    return (rt_step_render(scp, txstep, rep, buf, buflen));
  rt_fmt(user, sizeof(user), stp->user, rep);
  if (stp->from != NULL)
    rt_fmt(from, sizeof(from), stp->from, rep);
  else
    snprintf(from, sizeof(from), "<sip:%s@" RT_PEER_HOST ">;tag=rt-%zu-%u",
      user, stepi, rep);
  if (stp->contact != NULL)
    rt_fmt(contact, sizeof(contact), stp->contact, rep);
  else
    snprintf(contact, sizeof(contact), "<sip:%s@" RT_PEER0 ">;expires=300",
      user);
  contact_hdr[0] = '\0';
  if (stp->contact == NULL || strcmp(stp->contact, RT_OMIT) != 0)
    snprintf(contact_hdr, sizeof(contact_hdr), "Contact: %s\r\n", contact);
  expires_hdr[0] = '\0';
  if (stp->expires != NULL)
    snprintf(expires_hdr, sizeof(expires_hdr), "Expires: %s\r\n",
      stp->expires);
  blen = snprintf(buf, buflen,
    "REGISTER sip:" RT_REGISTRAR_HOST " SIP/2.0\r\n"
    "Via: SIP/2.0/UDP " RT_PEER_HOST ":%u;branch=z9hG4bK-rt-%s-%zu-%u\r\n"
    "Max-Forwards: 70\r\n"
    "From: %s\r\n"
    "To: <sip:%s@" RT_PEER_HOST ">\r\n"
    "Call-ID: rt-%s-%s\r\n"
    "CSeq: %zu REGISTER\r\n"
    "%s%s"
    "Content-Length: 0\r\n\r\n",
    (unsigned int)(RT_PEER_PORT0 + stp->peer), scp->name, stepi, rep, from,
    stp->to != NULL ? stp->to : user, scp->name, user, (stepi + 1) * 100 + rep, contact_hdr, expires_hdr);
  assert(blen >= 0 && (size_t)blen < buflen);
  return ((size_t)blen);
}

/* The value of the header (of its name, or compact form) in a message */
static bool
rt_header_value(const char *msg, size_t len, const char *name,
  const char *cname, char *buf, size_t buflen)
{
  const char *cp, *ep, *eol, *vp;
  size_t nlen, vlen;

  ep = msg + len;
  for (cp = msg; cp < ep; cp = eol + 2) {
    eol = memchr(cp, '\r', (size_t)(ep - cp));
    if (eol == NULL || eol + 1 >= ep || eol[1] != '\n' || eol == cp)
      return (false);
    vp = memchr(cp, ':', (size_t)(eol - cp));
    if (vp == NULL)
      continue;
    nlen = (size_t)(vp - cp);
    while (nlen > 0 && (cp[nlen - 1] == ' ' || cp[nlen - 1] == '\t'))
      nlen--;
    if (!((nlen == strlen(name) && strncasecmp(cp, name, nlen) == 0) ||
          (nlen == strlen(cname) && strncasecmp(cp, cname, nlen) == 0)))
      continue;
    for (vp++; vp < eol && (*vp == ' ' || *vp == '\t'); vp++)
      continue;
    vlen = (size_t)(eol - vp);
    if (vlen >= buflen)
      return (false);
    memcpy(buf, vp, vlen);
    buf[vlen] = '\0';
    return (true);
  }
  return (false);
}

void
rt_observe_response(struct rt_observed *obsp, const void *buf, size_t len,
  unsigned int peer)
{
  const char *msg = buf;
  unsigned int i;
  int code;

  if (obsp->nresp == RT_MAX_RESP || len < 12 ||
      memcmp(msg, "SIP/2.0 ", 8) != 0 || !isdigit((unsigned char)msg[8]) ||
      !isdigit((unsigned char)msg[9]) || !isdigit((unsigned char)msg[10]) ||
      msg[11] != ' ') {
    obsp->nresp_other++;
    return;
  }
  code = (msg[8] - '0') * 100 + (msg[9] - '0') * 10 + (msg[10] - '0');
  i = obsp->nresp++;
  obsp->status[i] = code;
  obsp->resp_peer[i] = peer;
  if (!rt_header_value(msg, len, "Contact", "m", obsp->contact[i],
        sizeof(obsp->contact[i])))
    obsp->contact[i][0] = '\0';
}

void
rt_observe_event(struct rt_observed *obsp, const struct netsim_sip_event *evp)
{

  if (evp->type == NETSIM_SIP_EVENT_ERROR && !evp->session.valid) {
    obsp->nerrors++;
    return;
  }
  if (evp->type != NETSIM_SIP_EVENT_REGISTERED) {
    obsp->nevents_other++;
    return;
  }
  obsp->nregistered++;
  snprintf(obsp->registered_user, sizeof(obsp->registered_user), "%.*s",
    (int)evp->peer_user.l, evp->peer_user.s.ro);
}

#define WHY(...) do { snprintf(why, whylen, __VA_ARGS__); return (false); } \
  while (0)

bool
rt_step_check(const struct rt_step *stp, unsigned int rep,
  const struct rt_observed *obsp, const struct netsim_sip *sp,
  uint64_t now_ms, char *why, size_t whylen)
{
  const struct usipy_sip_registrar_binding *bp, *ibp;
  struct netsim_sip_peer_target pt;
  struct usipy_str ustr;
  char user[RT_USER_BUFSIZE], exp[RT_HDR_BUFSIZE];
  unsigned int nexp, i, nbound;

  rt_fmt(user, sizeof(user), stp->user != NULL ? stp->user : "", rep);
  for (nexp = 0; nexp < RT_MAX_RESP && stp->status[nexp] != 0; nexp++)
    continue;
  if (obsp->nresp_other != 0)
    WHY("%u responses not SIP ones (or too many)", obsp->nresp_other);
  if (obsp->nresp != nexp) {
    char got[64];
    size_t off = 0;

    got[0] = '\0';
    for (i = 0; i < obsp->nresp; i++)
      off += (size_t)snprintf(got + off, sizeof(got) - off, " %d",
        obsp->status[i]);
    WHY("%u responses (%s ), expected %u", obsp->nresp, got, nexp);
  }
  for (i = 0; i < nexp; i++) {
    if (obsp->status[i] != stp->status[i])
      WHY("response %u is %d, expected %d", i, obsp->status[i],
        stp->status[i]);
    if (obsp->resp_peer[i] != (stp->reply_peer.set ? stp->reply_peer.n :
          stp->peer))
      WHY("response %u to peer %u, expected %u", i, obsp->resp_peer[i],
        stp->reply_peer.set ? stp->reply_peer.n : stp->peer);
    if (obsp->status[i] == 200 && stp->ok_contact != NULL) {
      rt_fmt(exp, sizeof(exp), stp->ok_contact, rep);
      if (strcmp(obsp->contact[i], exp) != 0)
        WHY("200's Contact '%s', expected '%s'", obsp->contact[i], exp);
    }
  }
  if (obsp->nevents_other != 0)
    WHY("%u events other than REGISTERED and ERROR", obsp->nevents_other);
  if (obsp->nerrors != stp->nerrors)
    WHY("%u ERROR events, expected %u", obsp->nerrors, stp->nerrors);
  if (obsp->nregistered != stp->nregistered)
    WHY("%u REGISTERED events, expected %u", obsp->nregistered,
      stp->nregistered);
  if (obsp->nregistered != 0 && strcmp(obsp->registered_user, user) != 0)
    WHY("REGISTERED for '%s', expected '%s'", obsp->registered_user, user);
  /* The user's first binding, in the table's slot order */
  ustr = (struct usipy_str){.s.ro = user, .l = strlen(user)};
  bp = usipy_sip_registrar_find(&sp->registrar, &ustr, NULL);
  switch (stp->binding) {
    case RT_BINDING_ANY:
      break;

    case RT_BINDING_NONE:
      if (bp != NULL)
        WHY("'%s' bound to '%.*s', expected none", user,
          (int)bp->contact_len, bp->contact);
      break;

    case RT_BINDING_SET:
      if (bp == NULL)
        WHY("'%s' not bound", user);
      if (stp->bound_contact != NULL)
        rt_fmt(exp, sizeof(exp), stp->bound_contact, rep);
      else
        snprintf(exp, sizeof(exp), "sip:%s@" RT_PEER0, user);
      if (bp->contact_len != strlen(exp) ||
          memcmp(bp->contact, exp, bp->contact_len) != 0)
        WHY("'%s' bound to '%.*s', expected '%s'", user,
          (int)bp->contact_len, bp->contact, exp);
      /* Where the registrar has it (a name: where NetSim resolves it) */
      if (usipy_sip_registrar_binding_target(bp, &pt.target) != 0 &&
          !registrar_peer_target(bp, &pt))
        WHY("'%s' bound to no target", user);
      if (pt.target.host.l != strlen(stp->bound_host != NULL ?
            stp->bound_host : RT_PEER_HOST) ||
          memcmp(pt.target.host.s.ro, stp->bound_host != NULL ?
            stp->bound_host : RT_PEER_HOST, pt.target.host.l) != 0 ||
          pt.target.host.s.ro[pt.target.host.l] != '\0')
        WHY("'%s' bound to host '%.*s'", user, (int)pt.target.host.l,
          pt.target.host.s.ro);
      if (pt.target.port != (stp->bound_port != 0 ? stp->bound_port :
            RT_PEER_PORT0))
        WHY("'%s' bound to port %u", user, (unsigned int)pt.target.port);
      if (pt.target.af != (stp->bound_af != 0 ? stp->bound_af : AF_INET) ||
          pt.target.transport != USIPY_SIP_TM_TRANSPORT_UDP)
        WHY("'%s' bound as af %d transport %d", user, pt.target.af,
          (int)pt.target.transport);
      if (bp->expires_at_ms < now_ms ||
          bp->expires_at_ms - now_ms != stp->remaining_ms)
        WHY("'%s' expires at %llu, %llu ms from now %llu, expected %llu",
          user, (unsigned long long)bp->expires_at_ms,
          (unsigned long long)(bp->expires_at_ms - now_ms),
          (unsigned long long)now_ms,
          (unsigned long long)stp->remaining_ms);
      /* Where an INVITE to the user goes: the first binding of an IPv4
         target */
      ibp = registrar_find(sp, &ustr, &pt);
      if (stp->invite_contact == NULL) {
        if (ibp != bp)
          WHY("an INVITE to '%s' to another binding than its first", user);
      } else if (strcmp(stp->invite_contact, RT_OMIT) == 0) {
        if (ibp != NULL)
          WHY("an INVITE to '%s' to '%.*s', expected none", user,
            (int)ibp->contact_len, ibp->contact);
      } else {
        rt_fmt(exp, sizeof(exp), stp->invite_contact, rep);
        if (ibp == NULL || ibp->contact_len != strlen(exp) ||
            memcmp(ibp->contact, exp, ibp->contact_len) != 0 ||
            pt.contact_uri.s.ro != ibp->contact)
          WHY("an INVITE to '%s' to '%.*s', expected '%s'", user,
            ibp != NULL ? (int)ibp->contact_len : 4,
            ibp != NULL ? ibp->contact : "none", exp);
      }
      break;
  }
  if (stp->nbound.set) {
    for (nbound = 0, i = 0; i < NETSIM_SIP_MAX_REGISTERED; i++)
      nbound += sp->registrar_bindings[i].valid ? 1 : 0;
    if (nbound != stp->nbound.n)
      WHY("%u bindings, expected %u", nbound, stp->nbound.n);
  }
  return (true);
}

enum rt_verdict
rt_step_verdict(const struct rt_step *stp, bool matched)
{

  if (stp->xfail != NULL)
    return (matched ? RT_XPASS : RT_XFAIL);
  return (matched ? RT_PASS : RT_FAIL);
}

const char *
rt_verdict_name(enum rt_verdict v)
{

  switch (v) {
    case RT_PASS:
      return ("PASS");
    case RT_FAIL:
      return ("FAIL");
    case RT_XFAIL:
      return ("XFAIL");
    case RT_XPASS:
      return ("XPASS");
  }
  return ("?");
}

void
rt_report(struct rt_totals *totp, const char *scenario, size_t stepi,
  unsigned int rep, const struct rt_step *stp, enum rt_verdict v,
  const char *why)
{
  char repbuf[16];

  repbuf[0] = '\0';
  if (stp->repeat != 0)
    snprintf(repbuf, sizeof(repbuf), ".%u", rep);
  totp->n[v]++;
  if (stp->limit != NULL && v == RT_PASS)
    totp->nlimit++;
  printf("%-5s %s/%zu%s: %s", stp->limit != NULL && v == RT_PASS ?
    "LIMIT" : rt_verdict_name(v), scenario, stepi + 1, repbuf, stp->what);
  if (v == RT_FAIL || v == RT_XPASS)
    printf(" -- %s", v == RT_FAIL ? why : "passes, expected to fail");
  if (v == RT_XFAIL)
    printf(" -- %s [%s]", stp->xfail, why);
  if (stp->limit != NULL && v == RT_PASS)
    printf(" -- %s", stp->limit);
  printf("\n");
}

bool
rt_totals_report(const char *prog, const struct rt_totals *totp, bool ok)
{

  printf("%s: %u PASS (%u of them LIMIT), %u XFAIL, %u FAIL, %u XPASS\n",
    prog, totp->n[RT_PASS], totp->nlimit, totp->n[RT_XFAIL],
    totp->n[RT_FAIL], totp->n[RT_XPASS]);
  if (!ok || totp->n[RT_FAIL] != 0 || totp->n[RT_XPASS] != 0) {
    printf("%s: FAIL\n", prog);
    return (false);
  }
  printf("%s: OK\n", prog);
  return (true);
}
