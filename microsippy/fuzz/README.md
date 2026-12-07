# SIP receive-path fuzz harness (opt-in)

Defensive robustness harness for the usipy (microsippy) SIP receive path,
built with the OSS-Fuzz / libFuzzer engine flags. One input is a stream
of received UDP packets. For each input the harness creates one
transaction manager (TM) (UDP, 2 transactions, no request callback, as
`usipy_register_cli`), passes every packet in order, synchronously, to
`usipy_sip_tm_handle_incoming()` on that TM, and then destroys the TM.
`usipy_sip_tm_handle_incoming()` is the first function the POSIX CLIs
(`ua_cli`, `usipy_register_cli`) call on a packet after `recv(2)`; it
parses the message, extracts the transaction id and matches it. The CLIs
are not changed. Each call gets the packet's peer address and port from
the input, the fixed local address `0.0.0.0:0`/UDP, zero timer policy and
a clock that starts at 1000 ms and advances 1 ms per packet.

## Input format

The input is cut into records with the framing of rtpproxy's fuzz helper
`rfz_get_chunk()` (`scripts/fuzz/rfz_chunk.c`, used by
`fuzz_rtp_session.c`):

```
input   = record*
record  = length-prefix body
length-prefix: bytes b0..bn; every byte except the last is 255, and
               len(body) = b0 + ... + bn + 1   (e.g. 0x04 -> 5 bytes,
               0xff 0x0e -> 270 bytes)
body    = flags  addr  port  payload
flags   = 1 byte; bit 0 set: IPv6 peer, clear: IPv4 peer; registrar
          build only: bit 1 set: an hour after the record before, bit 2
          set: handled by the registrar with replace; other bits unused
addr    = 4 bytes (IPv4) or 16 bytes (IPv6), network byte order
port    = 2 bytes, big-endian
payload = the packet bytes, passed to the TM unchanged (0..2048 bytes)
```

The peer is passed as the public `struct usipy_sip_tm_addr` the CLIs use
(`af`, `port`, `USIPY_SIP_TM_TRANSPORT_UDP`, numeric `host` text from
`inet_ntop(3)`). Each payload is copied into a buffer of exactly its
length, so a read past the packet is caught by the sanitizer.

Records are taken until one of these, as in `fuzz_rtp_session.c`:

- at most one byte of input is left;
- a body is shorter than its header (7 bytes for IPv4, 19 for IPv6);
- a payload is longer than 2048 bytes (the CLIs' receive buffer).

A record running past the end of the input is cut to the bytes left, so
the last packet may be truncated. As in `rfz_get_chunk()`, a length
prefix with q 255 bytes is only read whole if more than 256 * q bytes
are left; otherwise it stops early and the remaining bytes are read as
other, shorter records. Records never extend past the input.

No packet is sent or received: there is no socket I/O, and
`usipy_sip_tm_run()`, the only TM function that transmits, is never
called. `usipy_sip_tm_ctor()` takes its local address from an
`AF_INET`/`AF_INET6` socket with `getsockname(2)` and does nothing else
with it, so the harness creates one `AF_INET` datagram socket per process
for it, never bound, connected, read or written (local address
`0.0.0.0:0`).

It is **opt-in**: the option `USIPY_FUZZ` defaults to `OFF`, so the
default POSIX build (and everything else) is unchanged. No fuzz corpus,
seeds or campaign configuration is shipped or run from this tree.

## Files

| File                   | Purpose                                            |
|------------------------|----------------------------------------------------|
| `fuzz_sip_recv.c`      | `LLVMFuzzerTestOneInput()`: record stream -> `usipy_sip_tm_handle_incoming()` on one TM |
| `fuzz_sip_recv.h`      | record layout, framing and the smoke driver's observer hook |
| `fuzz_sip_recv_smoke.c`| fixed-input smoke driver and stream writer (no fuzzing) |
| `CMakeLists.txt`       | opt-in CMake targets                               |
| `oss-fuzz/build.sh`    | OSS-Fuzz build script (staged integration file)    |
| `oss-fuzz/Dockerfile`  | OSS-Fuzz builder image: upstream `gcr.io/oss-fuzz-base/base-builder`, `WORKDIR $SRC/microsippy` (staged) |
| `oss-fuzz/project.yaml`| OSS-Fuzz project metadata (staged integration file)|

## Local build (POSIX)

Default build, unchanged:

```sh
cmake -B build -S platforms/posix
cmake --build build
```

Fuzz harness build (clang recommended, `-fsanitize=fuzzer,address`):

```sh
CC=clang CXX=clang++ cmake -B build-fuzz -S platforms/posix -DUSIPY_FUZZ=ON
cmake --build build-fuzz --target usipy_fuzz_sip_recv usipy_fuzz_sip_recv_smoke
```

Sanitizers can be overridden via `USIPY_FUZZ_SANITIZERS` (local builds
default to `address`); the engine is a link-time-only flag on the harness
target (`USIPY_FUZZ_ENGINE`, local default `fuzzer`), mirroring how
OSS-Fuzz links harnesses with `$LIB_FUZZING_ENGINE`.

In an OSS-Fuzz environment (detected via the `LIB_FUZZING_ENGINE`
environment variable) the build adds no sanitizer or engine flags of its
own: instrumentation comes from `CFLAGS`/`CXXFLAGS`/`LDFLAGS` and the
engine from `LIB_FUZZING_ENGINE`, so the environment's engine and
sanitizer selection is honored and nothing is hardcoded.

### Fixed-input smoke check

Wraps fixed local SIP samples (the `.raw` files from `scripts/`, as used
by the POSIX test suite) in records without changing their bytes, and
feeds them through the harness entry point under ASAN. The files take
turns between two fixed peers, `192.0.2.10:5060` and
`[2001:db8::20]:5070`. For every packet the harness dispatches, the
driver checks the peer address, port and transport, the payload length
and bytes, its offset in the input, the record order, and that all
records of an input share one TM. It runs:

- each file as a one-record stream;
- all files as one stream (`multi.stream`), from both peers, on one TM;
- every prefix of `multi.stream`: whole records, then a truncated last
  packet; where the prefix cuts a length prefix it only checks that the
  whole records came through and nothing was read past the input;
- 2048-byte and empty payloads, and streams ended by a 2049-byte payload
  or a short IPv6 header.

```sh
./build-fuzz/fuzz/usipy_fuzz_sip_recv_smoke -o streams scripts/*.raw
./build-fuzz/fuzz/usipy_fuzz_sip_recv streams/*.stream
```

The driver needs at least two files. Expected: a `record ...` line per
packet, `smoke: all OK`, exit status 0, no ASAN reports. `-o DIR` writes
the framed streams (`<file>.stream` per file plus `multi.stream`), which
the second command runs through the libFuzzer binary, as CI does. The
inputs are fixed; this performs no mutation, no crash hunting and no
campaign.

CI then fuzzes for real, within a bound: it builds the harness with
each of ASan, UBSan and MSan, starts libFuzzer from those framed
streams and runs it for 10 minutes, forked over the runner's cores. A
crash or a sanitizer's report fails the job, which uploads the input
that caused it; in fork mode a timeout or an out-of-memory doesn't.

## OSS-Fuzz integration (staged)

The three files under `fuzz/oss-fuzz/` are the standard OSS-Fuzz project
integration files (`build.sh`, `Dockerfile`, `project.yaml`). They are
staged here for review; the maintainers copy them into an OSS-Fuzz
checkout as `projects/microsippy/build.sh`, `projects/microsippy/Dockerfile`
and `projects/microsippy/project.yaml` (field names follow the OSS-Fuzz
project schema, e.g. `projects/libxml2`, `projects/expat`).

Layout (the OSS-Fuzz infrastructure does **not** auto-clone the project
and does **not** auto-copy the build script — the image must do both,
following the `projects/libxml2` pattern):

- `Dockerfile` (`FROM gcr.io/oss-fuzz-base/base-builder`): clones the
  source with `git clone --depth 1` into `$SRC/microsippy`, sets
  `WORKDIR $SRC/microsippy`, and `COPY build.sh $SRC/.` so the
  infrastructure can source it from `$SRC/build.sh`.
- `build.sh`: runs from the source root (it `cd`s to `$SRC/microsippy`
  if invoked from elsewhere), configures the POSIX CMake build with
  `-DUSIPY_FUZZ=ON` (plus the standard `$CMAKE_ARGS` hook), passes the
  OSS-Fuzz `CFLAGS`/`CXXFLAGS`/`LDFLAGS` through to CMake, and ships the
  `usipy_fuzz_sip_recv` harness to `$OUT` as `fuzz_sip_recv`. The libFuzzer
  engine flag (`$LIB_FUZZING_ENGINE`) is applied at the harness link
  step only, which is also what keeps CMake's compiler checks working.
- `project.yaml`: homepage, `language: c`, `primary_contact` (the
  verified maintainer email), `main_repo`, `sanitizers: [address]`,
  `fuzzing_engines: [libfuzzer]` (lowercase, per the schema).

**Upstream-first requirement:** because the Dockerfile clones the public
upstream repository, the opt-in CMake harness (`fuzz/` plus the
`platforms/posix` changes, i.e. this work) must be merged into upstream
first, or the OSS-Fuzz build will clone a source tree without the
`USIPY_FUZZ` option and fail. To test a branch or a local checkout
before the merge, the maintainer overrides the Dockerfile: point the
`git clone` URL at a fork carrying the `fuzz/` work, or replace the
clone line with a copy of the local checkout.

Nothing in this repository executes or pushes to an OSS-Fuzz checkout.

## Limitations

- Single harness. The TM starts empty for each input and the harness
  creates no transactions, so responses are only matched against an empty
  table (`USIPY_SIP_TM_ERR_NOT_FOUND`), and new requests get no request
  callback (`USIPY_SIP_TM_ERR_UNSUPPORTED`, as in `usipy_register_cli`).
  Nothing in this path creates a transaction, so the TM stays empty and
  packets in one stream do not yet affect each other; a request callback
  that creates UAS transactions (as `ua_cli` has) would be needed for that.
- Timers never fire, because `usipy_sip_tm_run()` is never called.
- The poll/recv loop and error handling of the CLIs are not exercised.
- Verified locally with clang 21 / ASAN + libFuzzer smoke only; the
  OSS-Fuzz container build has not been executed here (the staged
  `build.sh` was dry-run offline with an OSS-Fuzz-style environment:
  `CC`/`CXX` plain drivers, sanitizer `CFLAGS`/`CXXFLAGS`/`LDFLAGS`,
  `LIB_FUZZING_ENGINE=-fsanitize=fuzzer`).
- Local default is ASAN; UBSan is not enabled in the local build. The
  staged `project.yaml` requests address only, matching the verified
  configuration.
