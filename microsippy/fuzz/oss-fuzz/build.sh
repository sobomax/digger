#!/bin/bash -eu
# OSS-Fuzz runs this from the Dockerfile WORKDIR; CI uses the checkout root.
if [[ ! -d platforms/posix ]]; then
  cd "${SRC:?}/microsippy"
fi

# CMake imports CC, CXX, CFLAGS, CXXFLAGS and LDFLAGS on first configure.
cmake -S platforms/posix -B build -DUSIPY_FUZZ=ON ${CMAKE_ARGS:-}
cmake --build build --target usipy_fuzz_sip_recv usipy_fuzz_sip_registrar
cp build/fuzz/usipy_fuzz_sip_recv "${OUT:?}/fuzz_sip_recv"
cp build/fuzz/usipy_fuzz_sip_registrar "${OUT:?}/fuzz_sip_registrar"
