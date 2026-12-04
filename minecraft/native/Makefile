# libnerdle_mc：libnerdle 静态库 + mc_bridge，供 Minecraft 模组通过 Java FFM 加载。
# 用法：make          生成 build/libnerdle_mc.dylib（Linux 为 .so）
#       make test     编译并运行桥接层测试
CC     ?= cc
CORE   := ../../core
override CFLAGS += -O2 -std=c11 -D_GNU_SOURCE -Wall -Wextra -fPIC -I$(CORE)/include
LDLIBS += -lm -lpthread

UNAME_S := $(shell uname -s 2>/dev/null)
UNAME_M := $(shell uname -m 2>/dev/null)
CORE_LIB := $(CORE)/build/$(UNAME_S)-$(UNAME_M)/libnerdle.a
CORE_PIC := $(CORE)/build/$(UNAME_S)-$(UNAME_M)/pic
ifeq ($(UNAME_S),Darwin)
  OUT := build/libnerdle_mc.dylib
  SHFLAGS := -dynamiclib -install_name @rpath/libnerdle_mc.dylib
else
  OUT := build/libnerdle_mc.so
  SHFLAGS := -shared
endif

all: $(OUT)

core:
	$(MAKE) -C $(CORE)

# 共享库需要位置无关代码：使用 core 构建出的 pic 目标文件
$(OUT): mc_bridge.c mc_bridge.h core
	@mkdir -p build
	$(CC) $(CFLAGS) $(SHFLAGS) -o $@ mc_bridge.c $(CORE_PIC)/*.o $(LDLIBS)

build/test_bridge: test_bridge.c mc_bridge.c mc_bridge.h core
	@mkdir -p build
	$(CC) $(CFLAGS) -o $@ test_bridge.c mc_bridge.c $(CORE_LIB) $(LDLIBS)

test: build/test_bridge
	build/test_bridge $(CORE)/data

clean:
	rm -rf build

.PHONY: all core test clean
