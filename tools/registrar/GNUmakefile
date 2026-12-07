# Standalone build of the NetSim local registrar test tools: the real
# netsim_sip*.c and the vendored microsippy, without SDL or the game (see
# README.md). The game's own build (../../GNUmakefile, ../../CMakeLists.txt)
# is not touched by this one.
#
#   make -C tools/registrar check            registrar_test + fuzz smoke
#   make -C tools/registrar fuzz \
#     CC=clang CFLAGS='-O1 -fsanitize=address,undefined,fuzzer-no-link \
#       -fno-omit-frame-pointer -g' LIB_FUZZING_ENGINE=-fsanitize=fuzzer
#
# CFLAGS/LDFLAGS are taken as given (sanitizers included); the defaults
# below build everything with ASan and UBSan.

TOP	:= ../..
B	?= build
CC	?= cc
CFLAGS	?= -O1 -g -fno-omit-frame-pointer \
	-fsanitize=address,undefined -fno-sanitize-recover=undefined
LDFLAGS	?=
LIB_FUZZING_ENGINE ?= -fsanitize=fuzzer

MSRC	= microsippy/src
MPOSIX	= microsippy/platforms/posix

# The byte order microsippy reads words in, as the game's GNUmakefile has it
ifeq ($(origin USIPY_BIGENDIAN),undefined)
USIPY_BIGENDIAN := $(if $(filter 4321,$(shell echo __BYTE_ORDER__ | \
  $(CC) -E -P - 2>/dev/null)),1,0)
endif
ifneq ($(filter-out 0 1,$(USIPY_BIGENDIAN))$(words $(USIPY_BIGENDIAN)),1)
$(error USIPY_BIGENDIAN is '$(USIPY_BIGENDIAN)', not 0 or 1)
endif

RT_CPPFLAGS = -std=gnu11 -Wall -Wextra -Wno-unused-parameter \
	-Wno-sign-compare -Wno-missing-field-initializers \
	-DUSIPY_BIGENDIAN=$(USIPY_BIGENDIAN) \
	-I$(B) -I$(TOP) -I$(TOP)/$(MSRC) -I$(TOP)/$(MPOSIX) \
	-I$(TOP)/$(MPOSIX)/usipy_port -I.

# The time netsim_sip goes by is the tools' (rt_clock.c)
RT_WRAP_CLOCK = -Wl,--wrap=netsim_monotonic_ns
# The fuzz harness sends nothing: what netsim_sip would send is kept
# (rt_fuzz_net.c), and only numeric hosts are taken (no DNS)
RT_WRAP_NET = -Wl,--wrap=netsim_socket_sendto \
	-Wl,--wrap=netsim_sockaddr_resolve_udp

# netsim_sip's own sources, as the game builds them (GNUmakefile's
# DIGGER_SIP_COMMON_OBJS, DIGGER_SIP_POSIX_OBJS and the netsim_sip* objects
# netsim.o uses), DIGGER_INSTRUMENTATION off
NETSIM_SRCS = \
	netsim_sip.c \
	netsim_sip_registrar.c \
	netsim_sip_sdp.c \
	netsim_sip_platform.c \
	netsim_platform.c \
	digger_log.c \
	spinlock.c \
	$(MSRC)/external/mackron_md5/md5.c \
	$(MSRC)/usipy_sip_tm.c \
	$(MSRC)/usipy_sip_tm_uac.c \
	$(MSRC)/usipy_sip_tm_uas.c \
	$(MSRC)/usipy_sip_tm_dialog.c \
	$(MSRC)/sip_ua/usipy_sip_ua.c \
	$(MSRC)/sip_ua/usipy_sip_ua_idle.c \
	$(MSRC)/sip_ua/usipy_sip_ua_trying.c \
	$(MSRC)/sip_ua/usipy_sip_ua_dialing.c \
	$(MSRC)/sip_ua/usipy_sip_ua_connected.c \
	$(MSRC)/sip_ua/usipy_sip_ua_disconnected.c \
	$(MSRC)/sip_ua/usipy_sip_ua_utils.c \
	$(MSRC)/usipy_sip_msg.c \
	$(MSRC)/usipy_msg_heap.c \
	$(MSRC)/usipy_str.c \
	$(MSRC)/usipy_sip_hdr.c \
	$(MSRC)/usipy_fast_parser.c \
	$(MSRC)/usipy_sip_hdr_db.c \
	$(MSRC)/usipy_sip_sline.c \
	$(MSRC)/usipy_misc.c \
	$(MSRC)/usipy_sip_method_db.c \
	$(MSRC)/usipy_sip_hdr_cseq.c \
	$(MSRC)/usipy_sip_hdr_via.c \
	$(MSRC)/usipy_sip_uri.c \
	$(MSRC)/usipy_sip_req.c \
	$(MSRC)/usipy_sip_hdr_onetoken.c \
	$(MSRC)/usipy_sip_hdr_nameaddr.c \
	$(MSRC)/usipy_sip_hdr_auth.c \
	$(MSRC)/usipy_sip_hdr_authz.c \
	$(MSRC)/usipy_sip_tid.c \
	$(MSRC)/usipy_sip_res.c \
	$(MSRC)/usipy_sip_response_utils.c \
	$(MSRC)/usipy_sip_tm_utils.c \
	$(MSRC)/usipy_sip_register.c \
	$(MSRC)/usipy_sip_registrar.c \
	$(MSRC)/usipy_sip_dialog.c \
	$(MSRC)/usipy_platform.c \
	$(MPOSIX)/usipy_platform_default.c

NETSIM_OBJS = $(addprefix $(B)/obj/,$(NETSIM_SRCS:.c=.o))

TOOL_COMMON = $(B)/rt_clock.o $(B)/rt_scenario.o
TEST_OBJS = $(B)/registrar_test.o $(TOOL_COMMON)
FUZZ_COMMON = $(B)/fuzz_registrar.o $(B)/rt_fuzz_net.o $(TOOL_COMMON)
SMOKE_OBJS = $(B)/fuzz_registrar_smoke.o $(FUZZ_COMMON)

SEEDS	= fuzz/seeds

all: $(B)/registrar_test $(B)/fuzz_registrar_smoke

fuzz: $(B)/fuzz_registrar

$(B)/digger_version.h:
	@mkdir -p $(B)
	cd $(TOP) && sh ./scripts/gen-build-info.sh $(abspath $@)

$(B)/obj/%.o: $(TOP)/%.c $(B)/digger_version.h
	@mkdir -p $(dir $@)
	$(CC) -c $(RT_CPPFLAGS) $(CFLAGS) $< -o $@

$(B)/%.o: %.c rt_clock.h rt_scenario.h fuzz_registrar.h $(B)/digger_version.h
	@mkdir -p $(B)
	$(CC) -c $(RT_CPPFLAGS) $(CFLAGS) $< -o $@

$(B)/registrar_test: $(TEST_OBJS) $(NETSIM_OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) $(RT_WRAP_CLOCK) -o $@ $^ -lpthread

$(B)/fuzz_registrar_smoke: $(SMOKE_OBJS) $(NETSIM_OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) $(RT_WRAP_CLOCK) $(RT_WRAP_NET) -o $@ $^ \
	  -lpthread

$(B)/fuzz_registrar: $(FUZZ_COMMON) $(NETSIM_OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) $(LIB_FUZZING_ENGINE) $(RT_WRAP_CLOCK) \
	  $(RT_WRAP_NET) -o $@ $^ -lpthread

check: $(B)/registrar_test $(B)/fuzz_registrar_smoke
	$(B)/registrar_test
	$(B)/fuzz_registrar_smoke -c $(SEEDS)

# Rewrites the checked-in seeds from the scenarios (rt_scenario.c)
seeds: $(B)/fuzz_registrar_smoke
	$(B)/fuzz_registrar_smoke -o $(SEEDS)

clean:
	rm -rf $(B)

.PHONY: all fuzz check seeds clean
