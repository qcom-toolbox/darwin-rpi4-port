# SPDX-License-Identifier: BSD-2-Clause
# M8b: FreeBSD sh from Apple's shell_cmds (Blueberry Pie port, pinned), built WITHOUT
# libedit (-DNO_HISTORY), so it needs only libSystem: no prebuilt ports on the root.
#
# Derived from blueberrypieos/shell_cmds debian/rules @1a96a6fa (BSD-2-Clause,
# Copyright (c) 2026 The Blueberry Pie OS Authors): same sources, generators and flags,
# minus libedit. Build in Ubuntu-26.04:  make -C userland/sh
TC      ?= /usr/lib/pietoolchain/toolchain
SDK     ?= $(TC)/sdk/MacOSX.platform/Developer/SDKs/MacOSX.sdk
CC      := $(TC)/bin/cc
HOSTCC  := /usr/bin/cc
SRC_REPO   := https://github.com/blueberrypieos/shell_cmds
SRC_COMMIT := 1a96a6fa76a3ec16333ab917443f76faf3e0c494
S       ?= /root/build/shell_cmds
OBJ     := $(CURDIR)/obj

CFLAGS  := -arch arm64 -mcpu=cortex-a72+nocrypto -isysroot $(SDK) -mmacosx-version-min=26.5 \
           -DTARGET_OS_EXCLAVECORE=0 -DTARGET_OS_EXCLAVEKIT=0 -Os -g -fno-common -fstack-protector-strong
LDFLAGS := -arch arm64 -isysroot $(SDK) -mmacosx-version-min=26.5 -Wl,-adhoc_codesign

SH_GEN  := $(OBJ)/gen
SH_SRCS := alias.c arith_yacc.c arith_yylex.c cd.c bltin/echo.c error.c eval.c exec.c \
	expand.c histedit.c input.c jobs.c mail.c main.c memalloc.c miscbltin.c mystring.c \
	options.c output.c parser.c redir.c show.c trap.c var.c
SH_OBJS := $(patsubst %.c,$(OBJ)/%.o,$(SH_SRCS)) $(OBJ)/kill.o $(OBJ)/printf.o \
	$(OBJ)/test.o $(OBJ)/builtins.o $(OBJ)/nodes.o $(OBJ)/syntax.o
SH_FLAGS := -DSHELL -DNO_HISTORY -I$(SH_GEN) -I$(S)/sh
HOST_BSD := '-D__FBSDID(x)=' '-D__dead2=__attribute__((__noreturn__))' \
	'-D__unused=__attribute__((__unused__))'
SH_GENERATED := $(addprefix $(SH_GEN)/,builtins.c builtins.h nodes.c nodes.h syntax.c syntax.h token.h)

all: sh

$(S)/.fetched:
	[ -d $(S)/.git ] || git clone -q $(SRC_REPO) $(S)
	git -C $(S) checkout -q $(SRC_COMMIT)
	test "$$(git -C $(S) rev-parse HEAD)" = $(SRC_COMMIT)
	touch $@

$(SH_GEN)/.done: $(S)/.fetched
	rm -rf $(SH_GEN)
	mkdir -p $(SH_GEN)
	cd $(SH_GEN) && sed 's/`mktemp -t ka`/`mktemp`/' $(S)/sh/mkbuiltins | sh -s -- $(S)/sh
	$(HOSTCC) $(HOST_BSD) -o $(SH_GEN)/mknodes $(S)/sh/mknodes.c
	cd $(SH_GEN) && ./mknodes $(S)/sh/nodetypes $(S)/sh/nodes.c.pat
	$(HOSTCC) $(HOST_BSD) -o $(SH_GEN)/mksyntax $(S)/sh/mksyntax.c
	cd $(SH_GEN) && ./mksyntax
	cd $(SH_GEN) && sed 's/`mktemp -t ka`/`mktemp`/' $(S)/sh/mktokens | sh -s
	touch $@

$(OBJ)/%.o: $(SH_GEN)/.done
	@mkdir -p $(dir $@)
	src=$(S)/sh/$*.c; [ -f $$src ] || src=$(SH_GEN)/$*.c; \
	$(CC) $(CFLAGS) $(SH_FLAGS) -c $$src -o $@
$(OBJ)/kill.o: $(SH_GEN)/.done
	$(CC) $(CFLAGS) $(SH_FLAGS) -c $(S)/kill/kill.c -o $@
$(OBJ)/printf.o: $(SH_GEN)/.done
	$(CC) $(CFLAGS) $(SH_FLAGS) -c $(S)/printf/printf.c -o $@
$(OBJ)/test.o: $(SH_GEN)/.done
	$(CC) $(CFLAGS) $(SH_FLAGS) -c $(S)/test/test.c -o $@

sh: $(SH_OBJS)
	$(CC) $(LDFLAGS) $^ -o $@

clean:
	rm -rf $(OBJ) sh

.PHONY: all clean
