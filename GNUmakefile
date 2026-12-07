CC	?= gcc
CFLAGS	+= -pipe
DIGGER_WARNINGS_AS_ERRORS ?= OFF
ifneq ($(filter 1 ON on YES yes TRUE true,$(DIGGER_WARNINGS_AS_ERRORS)),)
CFLAGS += -Werror
endif
ifeq (${BUILD_TYPE},production)
CFLAGS  += -O3
DIGGER_INSTRUMENTATION ?= OFF
else
CFLAGS  += -O0 -g3 -DDIGGER_DEBUG
DIGGER_INSTRUMENTATION ?= ON
endif
ifneq ($(filter 1 ON on YES yes TRUE true,$(DIGGER_INSTRUMENTATION)),)
CFLAGS += -DDIGGER_INSTRUMENTATION
endif
RCFLAGS = -D_SDL -D_SDL_SOUND -std=gnu11 -Wall -DNO_SND_FILTER #-DNO_SND_EFFECTS
# Clang warns about every libatomic operation on targets such as ARMv5.
# Keep the diagnostic on targets where integer atomics are always lock-free:
# __clang__ 1, __CLANG_ATOMIC_INT_LOCK_FREE 2 (no '#' to the shell, as for
# USIPY_BIGENDIAN below), unless CLANG_ATOMICS is given (the two values).
ifeq ($(origin CLANG_ATOMICS),undefined)
CLANG_ATOMICS := $(shell echo __clang__ __CLANG_ATOMIC_INT_LOCK_FREE | \
  $(CC) -E -P - 2>/dev/null)
endif
ifeq ($(word 1,$(CLANG_ATOMICS)),1)
ifneq ($(word 2,$(CLANG_ATOMICS)),2)
RCFLAGS += -Wno-atomic-alignment
endif
endif
OBJS	= main.o digger.o drawing.o sprite.o scores.o record.o edrf.o edrf_feed.o sound.o \
		sound_backend.o \
		newsnd.o ini.o input.o monster.o bags.o alpha.o vgagrafx.o \
	title_gz.o icon.o sdl_kbd.o sdl_vid.o sdl_timer.o sdl_snd.o \
	digger_math.o monster_obj.o digger_obj.o bullet_obj.o title_anim.o \
	cgagrafx.o keyboard.o soundgen.o spinlock.o game.o digger_log.o \
	netsim.o netsim_rx.o netsim_friends.o netsim_sip.o netsim_sip_registrar.o netsim_sip_sdp.o netsim_platform.o \
	netsim_instrument.o netsim_debug.o netsim_game.o state_hash.o $(MSRC)/external/mackron_md5/md5.o
NETSIM_OBJ = netsim.o
MSIP	= microsippy
MSRC	= $(MSIP)/src
MPOSIX	= $(MSIP)/platforms/posix
MWIN	= $(MSIP)/platforms/win32
DIGGER_SIP_COMMON_OBJS = \
	netsim_sip_platform.o \
	$(MSRC)/usipy_sip_tm.o \
	$(MSRC)/usipy_sip_tm_uac.o \
	$(MSRC)/usipy_sip_tm_uas.o \
	$(MSRC)/usipy_sip_tm_dialog.o \
	$(MSRC)/sip_ua/usipy_sip_ua.o \
	$(MSRC)/sip_ua/usipy_sip_ua_idle.o \
	$(MSRC)/sip_ua/usipy_sip_ua_trying.o \
	$(MSRC)/sip_ua/usipy_sip_ua_dialing.o \
	$(MSRC)/sip_ua/usipy_sip_ua_connected.o \
	$(MSRC)/sip_ua/usipy_sip_ua_disconnected.o \
	$(MSRC)/sip_ua/usipy_sip_ua_utils.o \
	$(MSRC)/usipy_sip_msg.o \
	$(MSRC)/usipy_msg_heap.o \
	$(MSRC)/usipy_str.o \
	$(MSRC)/usipy_sip_hdr.o \
	$(MSRC)/usipy_fast_parser.o \
	$(MSRC)/usipy_sip_hdr_db.o \
	$(MSRC)/usipy_sip_sline.o \
	$(MSRC)/usipy_misc.o \
	$(MSRC)/usipy_sip_method_db.o \
	$(MSRC)/usipy_sip_hdr_cseq.o \
	$(MSRC)/usipy_sip_hdr_via.o \
	$(MSRC)/usipy_sip_uri.o \
	$(MSRC)/usipy_sip_req.o \
	$(MSRC)/usipy_sip_hdr_onetoken.o \
	$(MSRC)/usipy_sip_hdr_nameaddr.o \
	$(MSRC)/usipy_sip_hdr_auth.o \
	$(MSRC)/usipy_sip_hdr_authz.o \
	$(MSRC)/usipy_sip_tid.o \
	$(MSRC)/usipy_sip_res.o \
	$(MSRC)/usipy_sip_response_utils.o \
	$(MSRC)/usipy_sip_tm_utils.o \
	$(MSRC)/usipy_sip_register.o \
	$(MSRC)/usipy_sip_registrar.o \
	$(MSRC)/usipy_sip_dialog.o \
	$(MSRC)/usipy_platform.o
DIGGER_SIP_POSIX_OBJS = \
	$(MPOSIX)/usipy_platform_default.o
DIGGER_SIP_WIN32_OBJS = \
	$(MWIN)/usipy_platform_default.o
DIGGER_SIP_OBJS = $(DIGGER_SIP_COMMON_OBJS)
DIGGER_EXTRA_DEPS =
DIGGER_VERSION_HDR =
WASM_BUILD_INFO =
WASM_DIST_DIR =
WASM_DIST_ARTIFACTS =

ARCH	?= LINUX
#ARCH	?= MINGW
#ARCH	?= FREEBSD
#ARCH	?= WASM
#ARCH	?= FooOS
include scripts/dep-versions.sub
SDL_VER ?= $(SDL_VER_DEFAULT)
ZLIB_VER ?= $(ZLIB_VER_DEFAULT)
MGW_PREF ?= i686-w64-mingw32
MINGW_DEPS_ROOT ?= ../
MGW64_PREF ?= x86_64-w64-mingw32
MINGW_LTO_FLAGS ?= -flto

ifdef CI_COVERAGE
CFLAGS += --coverage
LIBS += --coverage
endif

ifeq ($(ARCH),MINGW)
CC	=  ${MGW_PREF}-gcc
WINDRES	?=  windres
STRIP   ?= strip
CFLAGS	+= $(MINGW_LTO_FLAGS)
LIBS	+= $(MINGW_LTO_FLAGS)
OBJS	+= $(DIGGER_SIP_OBJS)
OBJS	+= $(DIGGER_SIP_WIN32_OBJS)
DIGGER_VERSION_HDR = digger_version.h
RCFLAGS	+= -DMINGW -DUSIPY_BIGENDIAN=0 -Dmain=SDL_main \
	-I./$(MSRC) -I./$(MWIN) -I./$(MWIN)/usipy_port \
	-I./$(MPOSIX) -I./$(MPOSIX)/usipy_port \
	-I${MINGW_DEPS_ROOT}/zlib-${ZLIB_VER} \
	-I${MINGW_DEPS_ROOT}/SDL2-${SDL_VER}/${MGW_PREF}/include/SDL2
LIBS	+= -mwindows -lmingw32 -L${MINGW_DEPS_ROOT}/SDL2-${SDL_VER}/${MGW_PREF}/lib -lSDL2main -lSDL2 -luser32 -lgdi32 -lwinmm -lws2_32 -L${MINGW_DEPS_ROOT}/zlib-${ZLIB_VER} -lz -lm
ifeq (${BUILD_TYPE},debug)
LIBS    += -mconsole
endif
ESUFFIX	=  .exe
OBJS	+=  digger.res
VPATH   += ./pkg/windows
endif

ifeq ($(ARCH),MINGW64)
CC      =  ${MGW64_PREF}-gcc
WINDRES ?=  windres
STRIP   ?=  strip
CFLAGS	+= $(MINGW_LTO_FLAGS)
LIBS	+= $(MINGW_LTO_FLAGS)
OBJS    += $(DIGGER_SIP_OBJS)
OBJS    += $(DIGGER_SIP_WIN32_OBJS)
DIGGER_VERSION_HDR = digger_version.h
RCFLAGS += -DMINGW -DUSIPY_BIGENDIAN=0 -Dmain=SDL_main \
	-I./$(MSRC) -I./$(MWIN) -I./$(MWIN)/usipy_port \
	-I./$(MPOSIX) -I./$(MPOSIX)/usipy_port \
	-I${MINGW_DEPS_ROOT}/zlib-${ZLIB_VER} \
	-I${MINGW_DEPS_ROOT}/SDL2-${SDL_VER}/${MGW64_PREF}/include/SDL2
LIBS    += -mwindows -lmingw32 -L${MINGW_DEPS_ROOT}/SDL2-${SDL_VER}/${MGW64_PREF}/lib -lSDL2main -lSDL2 -luser32 -lgdi32 -lwinmm -lws2_32 \
            -L${MINGW_DEPS_ROOT}/zlib-${ZLIB_VER}/${MGW64_PREF} -lz -lm
ifeq (${BUILD_TYPE},debug)
LIBS    += -mconsole
endif
ESUFFIX =  .exe
OBJS    +=  digger.res
VPATH   += ./pkg/windows
endif

# microsippy reads words of what it parses in the host's byte order: that
# of the compiler's __BYTE_ORDER__, 4321 for big endian (a compiler of none
# is taken for little endian), unless USIPY_BIGENDIAN is given (0 or 1).
# No '#' to the shell: GNU make 4.3 and later keep the backslash of a '\#'
# in a function call, older ones drop it.
ifeq ($(origin USIPY_BIGENDIAN),undefined)
USIPY_BIGENDIAN := $(if $(filter 4321,$(shell echo __BYTE_ORDER__ | \
  $(CC) -E -P - 2>/dev/null)),1,0)
endif
ifneq ($(filter-out 0 1,$(USIPY_BIGENDIAN))$(words $(USIPY_BIGENDIAN)),1)
$(error USIPY_BIGENDIAN is '$(USIPY_BIGENDIAN)', not 0 or 1)
endif

ifeq ($(ARCH),FREEBSD)
	OBJS	+= fbsd_sup.o	# strup()
	OBJS	+= $(DIGGER_SIP_COMMON_OBJS)
	OBJS	+= $(DIGGER_SIP_POSIX_OBJS)
	DIGGER_VERSION_HDR = digger_version.h
	RCFLAGS	+= -DFREEBSD -DUSIPY_BIGENDIAN=$(USIPY_BIGENDIAN) \
		-I./$(MSRC) -I./$(MPOSIX) \
		-I./$(MPOSIX)/usipy_port \
		$(shell pkg-config sdl2 --cflags)
	LIBS	+= $(shell pkg-config sdl2 --libs) -lz -lm -lX11 -lpthread
	ESUFFIX	=
endif

ifeq ($(ARCH),LINUX)
	OBJS	+= fbsd_sup.o	# strup()
	OBJS	+= $(DIGGER_SIP_COMMON_OBJS)
	OBJS	+= $(DIGGER_SIP_POSIX_OBJS)
	DIGGER_VERSION_HDR = digger_version.h
	RCFLAGS	+= -DLINUX -DUSIPY_BIGENDIAN=$(USIPY_BIGENDIAN) \
		-I./$(MSRC) -I./$(MPOSIX) \
		-I./$(MPOSIX)/usipy_port \
		$(shell pkg-config sdl2 --cflags)
	LIBS	+= $(shell pkg-config sdl2 --libs) -lz -lm -lX11 -lpthread
	ESUFFIX	=
endif

ifeq ($(ARCH),WASM)
CC      = emcc
CFLAGS  += -flto=full -DUNIX -s USE_SDL=2 -s USE_ZLIB=1
OBJS    := $(filter-out netsim.o netsim_rx.o,$(OBJS))
OBJS    += netsim_stubs.o
NETSIM_OBJ = netsim_stubs.o
OBJS    += ems_vid.o
OBJS    += ems_kbd.o
OBJS    += ems_store.o
OBJS    += fbsd_sup.o
WASM_BUILD_INFO = digger-build-info.js
WASM_DIST_DIR = web-dist
WASM_DIST_ARTIFACTS = digger.html digger.js digger.wasm $(WASM_BUILD_INFO)
DIGGER_EXTRA_DEPS += $(WASM_BUILD_INFO)
RCFLAGS += -DLINUX
LIBS    += -s ASYNCIFY -s EXPORTED_RUNTIME_METHODS=UTF8ToString \
	--emrun -lm --shell-file shell.html
ESUFFIX = .html
SSUFFIX = .wasm
STRIP   = llvm-strip
endif

ifeq ($(ARCH),FooOS)
OBJS	+=		# insert here the names of the files which contains various missing functions like strup() on Linux and FreeBSD
RCFLAGS	+= -DFooOS	# insert here additional compiler flags which required to find include files, trigger os-specific compiler behaviour etc.
LIBS	+= 		# insert here libs required to compile like zlib, SDL etc
ESUFFIX	=		# insert here suffix of the executable on your platform if any (like ".exe" on Win32)
endif

STRIP   ?= strip
SSUFFIX ?= ${ESUFFIX}

all: digger$(ESUFFIX)

digger$(ESUFFIX): $(OBJS) $(DIGGER_EXTRA_DEPS)
	$(CC) $(CFLAGS) -o digger$(ESUFFIX) $(OBJS) $(LIBS)
ifeq (${BUILD_TYPE},production)
	$(STRIP) --strip-unneeded digger$(SSUFFIX)
endif
ifneq ($(WASM_DIST_DIR),)
	mkdir -p $(WASM_DIST_DIR)
	cp $(WASM_DIST_ARTIFACTS) $(WASM_DIST_DIR)/
endif

%.o : %.c
	$(CC) -c $(RCFLAGS) $(CFLAGS) $< -o $@

ifneq ($(DIGGER_VERSION_HDR),)
$(DIGGER_VERSION_HDR):
	sh ./scripts/gen-build-info.sh $@

netsim_sip_platform.o: $(DIGGER_VERSION_HDR)
endif

ifneq ($(WASM_BUILD_INFO),)
$(WASM_BUILD_INFO):
	sh ./scripts/gen-build-info.sh $@
endif

%.res : %.rc
	$(WINDRES) $< -O coff -o $@

clean:
	rm -f $(OBJS) digger$(ESUFFIX) $(WASM_BUILD_INFO) $(DIGGER_VERSION_HDR) *.gcov *.gcda *.gcno
	rm -rf $(WASM_DIST_DIR)

ifdef TEST_TYPE
TT_VAR=	TEST_TYPES=$(TEST_TYPE)
else
TT_VAR=
endif

do-test:
	sh -x ./scripts/do-test-cmmn.sh
	SDL_VER=${SDL_VER} ZLIB_VER=${ZLIB_VER} MGW_PREF="${MGW_PREF}" \
	  MGW64_PREF="${MGW64_PREF}" sh -x ./scripts/do-test.sh
	env ${TT_VAR} sh ./scripts/do-test-run.sh

do-test-cmake:
	sh -x ./scripts/do-test-cmmn.sh
	sh -x ./scripts/do-test-cmake.sh
	env ${TT_VAR} sh ./scripts/do-test-run.sh

coverage-report:
	for s in $(OBJS); \
	do \
	  gcov "$${s%.o}.c"; \
	done

coverage-report-html:
	rm -rf ./digger_lcov
	lcov --directory . --capture --output-file digger_lcov/digger.info
	genhtml -o digger_lcov digger_lcov/digger.info
