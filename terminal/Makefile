# Nerdle 终端版（Linux、macOS、BSD、MSYS2/MinGW）
#   make          生成 ./nerdle
#   make check    自检（题库计数 + 300 局求解）
#   make clean

CC      ?= cc
CFLAGS  ?= -O2
# override：make CFLAGS=-g 时也保留必需选项
override CFLAGS += -std=c11 -D_GNU_SOURCE -Wall -Wextra -I../core/include
LDLIBS  += -lm

ifeq ($(OS),Windows_NT)
  EXE := nerdle.exe
else
  EXE := nerdle
  LDLIBS += -lpthread
endif

CORE := $(wildcard ../core/src/*.c)
APP  := main.c app.c batch.c common.c term.c
HDR  := $(wildcard *.h) ../core/include/nerdle.h ../core/src/nb_internal.h

# 目录在 Mac 与虚拟机之间共享：换了平台就要重新编译（否则会拿到另一平台的可执行文件）
PLAT  := $(shell uname -s 2>/dev/null)-$(shell uname -m 2>/dev/null)
STAMP := .built-$(PLAT)

$(EXE): $(APP) $(CORE) $(HDR) $(STAMP)
	$(CC) $(CFLAGS) $(APP) $(CORE) -o $@ $(LDLIBS)

$(STAMP):
	@rm -f .built-*
	@touch $@

UI_TEST := build/test-ui-$(PLAT)$(if $(filter Windows_NT,$(OS)),.exe,)
INPUT_TEST := build/test-input-$(PLAT)$(if $(filter Windows_NT,$(OS)),.exe,)

$(INPUT_TEST): tests/test_input.c term.c term.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) tests/test_input.c -o $@ $(LDLIBS)

input-check: $(INPUT_TEST)
	./$(INPUT_TEST)

$(UI_TEST): tests/test_ui.c app.c common.c term.c $(CORE) $(HDR)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) tests/test_ui.c common.c $(CORE) -o $@ $(LDLIBS)

ui-check: $(UI_TEST)
	./$(UI_TEST)

check: $(EXE)
	./$(EXE) --batch selftest

clean:
	rm -f nerdle nerdle.exe .built-*
	rm -rf build

.PHONY: check ui-check input-check clean
