# OSS-Fuzz builder image for the usipy (microsippy) SIP receive path.
#
# STAGED INTEGRATION FILE: copy into an OSS-Fuzz checkout as
# projects/microsippy/Dockerfile. It is not used from this repository.
#
# The OSS-Fuzz infrastructure does NOT auto-clone the project and does
# NOT auto-copy the build script, so this image (following the
# projects/libxml2 pattern) clones the source into $SRC/microsippy,
# sets the container WORKDIR to the source root and copies build.sh to
# $SRC/ where the build infrastructure sources it.
#
# Upstream-first: the clone points at the public upstream repository,
# so the opt-in CMake harness (fuzz/, USIPY_FUZZ) must be merged into
# upstream before the OSS-Fuzz build can succeed. To test a branch or
# a local checkout before the merge, maintainers override the clone
# here, e.g. point the URL at a fork carrying the fuzz/ work, or
# replace the RUN git clone line with a copy of the local checkout.
FROM gcr.io/oss-fuzz-base/base-builder

RUN git clone --depth 1 https://github.com/sobomax/microsippy.git "$SRC/microsippy"
WORKDIR $SRC/microsippy
COPY build.sh $SRC/.
