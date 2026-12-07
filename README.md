[![CI](https://github.com/sobomax/microsippy/actions/workflows/main.yml/badge.svg)](https://github.com/sobomax/microsippy/actions/workflows/main.yml)

# microsippy
Extremely fast and lean, yet fully functional, SIP (RFC3261) and RTP (RFC3550)
implementation tailored for high-performance SIP processing applications as well
as small and embedded devices.

## About
The microsippy project started with an idea to implement a lightweight framework
to bring SIP UAS/UAC functionality onto high-end MCU-class devices.
The ESP8266 was used as a reference platform.

Resulting SIP implementation not only achieved its original goal, but when
run on "conventional" CPUs has also demonstrated capability to outperform
state-of-the-art SIP engines of 2020, such as OpenSIPS and Kamailio by the
factor of 5-10x.

## Registrar
A `usipy_sip_register` parses a REGISTER: its To, From, Call-ID, CSeq,
Expires header and Contacts, each Contact's expires of its `expires`
parameter, else the Expires header's, else the default, and its q; a
Contact of `*` with an Expires of 0 is the wildcard.

A `usipy_sip_registrar` keeps a table of an address of record's
bindings, each to a Contact's target with its expires, q, Call-ID and
CSeq. `usipy_sip_registrar_handle()` answers a REGISTER
store-then-answer: it works out the REGISTER's changes without making
them, builds the 200, with all of the address of record's bindings,
on the request's transaction, commits them, and leaves the 200 to
`usipy_sip_tm_run()` to send; an error is the 400, 403, 404, 423 of a
Contact's expires under `min_expires`, as requested, before
`max_expires` shortens it, with its Min-Expires, or the 500 of a 200
too big for the transaction, each on the request's own.
A binding's Contact is matched by its URI's bytes, as they came; a
binding's target is the numeric address of its Contact URI's host, in
the binding's own bytes, which `usipy_sip_registrar_binding_target()`
makes a TM address of, always for UDP; a host name, which the registrar
doesn't resolve, gives none. A `max_expires`, if any, is at least the
`min_expires`. Bindings are reaped by `usipy_sip_registrar_reap()` of
their expires. With `replace`, a REGISTER that binds a Contact removes
the address of record's other bindings: one UA's Contacts at a time,
those of the last REGISTER. The last REGISTER wins: a late one of an old
UA, of another Call-ID, removes the newer UA's bindings.

## Fuzzing
With `USIPY_FUZZ=ON` the build gives the libFuzzer harnesses
`usipy_fuzz_sip_recv` and `usipy_fuzz_sip_registrar`, the latter
feeding a message into a registrar of its own, and the smoke tests of
them, which run the harnesses over `scripts/*.raw` and
`fuzz/seeds/registrar/*.raw`. CI smoke tests both paths over the
seeds with ASan, then fuzzes each of them for 10 minutes with each of
ASan, UBSan and MSan.

## Design
[Some notes](doc/DesignNotes).

## References
[IoT in the Age of SIP](https://www.youtube.com/watch?v=4ia9HhMWYDY) Presentation given at the OpenSIPS Developers Summit 2018 with some rationale.
