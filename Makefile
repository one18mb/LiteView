# 看图（LiteView）构建脚本
# 用法：
#   make            构建 build/LiteView.exe 与 build/LiteViewSelfTest.exe
#   make clean      清理 build/
#   make test       构建后运行 Windows 原生测试（WSL 环境）
#   make run        构建后从 Windows 本地副本启动（WSL 环境）
# 交叉工具链可通过命令行覆盖，例如：make CXX=g++ RC=windres

ifeq ($(origin CXX),default)
CXX := x86_64-w64-mingw32-g++
endif
RC ?= x86_64-w64-mingw32-windres

BUILD_DIR := build
OBJ_DIR := $(BUILD_DIR)/obj

CPPFLAGS := -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra
CXXFLAGS += -ffunction-sections -fdata-sections $(CPPFLAGS) -MMD -MP
LDFLAGS := -static -static-libgcc -static-libstdc++ \
           -Wl,--nxcompat -Wl,--dynamicbase -Wl,--high-entropy-va \
           -Wl,--major-os-version,6 -Wl,--minor-os-version,0 \
           -Wl,--major-subsystem-version,6 -Wl,--minor-subsystem-version,0 \
           -Wl,--gc-sections
APP_LIBS := -ld3d11 -ldxgi -ldxguid -ldwmapi -lversion \
            -luser32 -lgdi32 -lole32 -lshell32 -lshlwapi -ladvapi32
TEST_LIBS := -luser32 -lgdi32 -lole32 -lpsapi

APP_SRC := src/main.cpp src/viewer.cpp src/bench.cpp src/image_loader.cpp \
           src/assoc.cpp src/resample.cpp src/render_d3d.cpp
APP_OBJ := $(patsubst src/%.cpp,$(OBJ_DIR)/%.o,$(APP_SRC))
RES_OBJ := $(OBJ_DIR)/LiteView.res.o
TEST_SRC := src/selftest.cpp src/image_loader.cpp src/resample.cpp
TEST_OBJ := $(patsubst src/%.cpp,$(OBJ_DIR)/%.o,$(TEST_SRC))

# Linux 交叉环境的 windres 需要显式头文件目录；原生 mingw 环境自动探测不到时跳过
RC_INCLUDE ?= /usr/x86_64-w64-mingw32/include
RC_INC := $(if $(wildcard $(RC_INCLUDE)/windows.h),-I$(RC_INCLUDE))
RCFLAGS := -I res $(RC_INC) --codepage=65001

.PHONY: all clean test run

all: $(BUILD_DIR)/LiteView.exe $(BUILD_DIR)/LiteViewSelfTest.exe

$(BUILD_DIR)/LiteView.exe: $(APP_OBJ) $(RES_OBJ)
	@mkdir -p $(dir $@)
	$(CXX) $(APP_OBJ) $(RES_OBJ) -o $@ -mwindows $(LDFLAGS) -s $(APP_LIBS)

$(BUILD_DIR)/LiteViewSelfTest.exe: $(TEST_OBJ)
	@mkdir -p $(dir $@)
	$(CXX) $(TEST_OBJ) -o $@ $(LDFLAGS) -s $(TEST_LIBS)

$(OBJ_DIR)/%.o: src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(RES_OBJ): res/LiteView.rc res/LiteView.manifest res/app.ico res/donate.png
	@mkdir -p $(dir $@)
	$(RC) $(RCFLAGS) res/LiteView.rc -O coff -o $@

clean:
	rm -rf $(BUILD_DIR)

test: all
	./test.sh

run: all
	./run.sh

-include $(APP_OBJ:.o=.d) $(TEST_OBJ:.o=.d)
