# libnerdle：静态库（终端版链接）、共享库（Python ctypes 使用）与单元测试。
# 用法：make          生成 build/<系统>-<架构>/libnerdle.a 与共享库
#       make test     编译并运行单元测试
#       make test-exhaustive  全量开局库与暴力参照核对

CC      ?= cc
CFLAGS  ?= -O2
# override：即使命令行写了 make CFLAGS=-g，也保留下面这些必需选项
# -ffp-contract=off：不让编译器把 a + b*c 融合成一条乘加指令（arm64 上 clang 默认会融合，x86 默认不会），
# 否则 E4 曲线表在两种机器上差最低一位，全量开局库的同分取舍就会不同
override CFLAGS += -std=c11 -D_GNU_SOURCE -Wall -Wextra -Iinclude -ffp-contract=off
LDLIBS  += -lm -lpthread

# 项目目录在 Mac 与虚拟机之间共享，所以每个平台用自己的构建目录
UNAME_S := $(shell uname -s 2>/dev/null)
UNAME_M := $(shell uname -m 2>/dev/null)
B := build/$(UNAME_S)-$(UNAME_M)
ifeq ($(UNAME_S),Darwin)
  SHARED := $(B)/libnerdle.dylib
  SHFLAGS := -dynamiclib
else
  SHARED := $(B)/libnerdle.so
  SHFLAGS := -shared
endif

SRC  := $(wildcard src/*.c)
OBJ  := $(patsubst src/%.c,$(B)/obj/%.o,$(SRC))
PIC  := $(patsubst src/%.c,$(B)/pic/%.o,$(SRC))

all: $(B)/libnerdle.a $(SHARED)

$(B)/obj/%.o: src/%.c src/nb_internal.h include/nerdle.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/pic/%.o: src/%.c src/nb_internal.h include/nerdle.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -fPIC -c $< -o $@

$(B)/libnerdle.a: $(OBJ)
	ar rcs $@ $^

$(SHARED): $(PIC)
	$(CC) $(SHFLAGS) -o $@ $^ $(LDLIBS)

$(B)/test_core: tests/test_core.c $(B)/libnerdle.a
	$(CC) $(CFLAGS) $< $(B)/libnerdle.a -o $@ $(LDLIBS)

$(B)/test_input: tests/test_input.c $(B)/libnerdle.a
	$(CC) $(CFLAGS) $< $(B)/libnerdle.a -o $@ $(LDLIBS)

$(B)/test_cancel: tests/test_cancel.c $(B)/libnerdle.a
	$(CC) $(CFLAGS) $< $(B)/libnerdle.a -o $@ $(LDLIBS)

$(B)/test_exhaustive: tests/test_exhaustive.c $(B)/libnerdle.a
	$(CC) $(CFLAGS) $< $(B)/libnerdle.a -o $@ $(LDLIBS)

$(B)/test_learn: tests/test_learn.c $(B)/libnerdle.a
	$(CC) $(CFLAGS) $< $(B)/libnerdle.a -o $@ $(LDLIBS)

test-learn: $(B)/test_learn
	cd $(B) && ./test_learn

test-exhaustive: $(B)/test_exhaustive
	@rm -rf $(B)/exhaustive-tmp
	$(B)/test_exhaustive $(B)/exhaustive-tmp

test-cancel: $(B)/test_cancel
	$(B)/test_cancel

test-input: $(B)/test_input
	$(B)/test_input

test: $(B)/test_core
	cd $(B) && ./test_core

clean:
	rm -rf build

.PHONY: all test test-input test-cancel test-learn test-exhaustive clean
