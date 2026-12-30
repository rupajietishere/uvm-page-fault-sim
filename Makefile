CC          := gcc
NVCC        := nvcc
KDIR        ?= /lib/modules/$(shell uname -r)/build
PWD         := $(shell pwd)

# Compiler flags
CFLAGS      := -std=c11 -O2 -Wall -Wextra -Werror -pedantic -D_GNU_SOURCE -Iinclude -Iuser -g
NVCCFLAGS   := -O2 -std=c++14 -Iinclude -Iuser
CUDA_PATH   ?= /usr/local/cuda
LDFLAGS     := -L$(CUDA_PATH)/lib64 -lcudart -lpthread

# Directories & Targets
BUILD_DIR   := build
TARGET_BIN  := $(BUILD_DIR)/uvm_sim_bench
KMOD_DIR    := kmod

C_SRCS      := user/main.c user/uvm_runtime.c
CU_SRCS     := user/gpu_kernels.cu
C_OBJS      := $(patsubst user/%.c,$(BUILD_DIR)/%.o,$(C_SRCS))
CU_OBJS     := $(patsubst user/%.cu,$(BUILD_DIR)/%.cu.o,$(CU_SRCS))

.PHONY: all kmod user clean install-deps

all: kmod user

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

# Build Linux Kernel Module (uvm_sim_kmd.ko)
kmod:
	$(MAKE) -C $(KDIR) M=$(PWD)/$(KMOD_DIR) modules

# Build User-Space Runtime & CUDA Benchmark
user: $(BUILD_DIR) $(TARGET_BIN)

$(BUILD_DIR)/%.o: user/%.c include/uvm_sim_abi.h user/uvm_runtime.h
	$(CC) $(CFLAGS) -I$(CUDA_PATH)/include -c $< -o $@

$(BUILD_DIR)/%.cu.o: user/%.cu include/uvm_sim_abi.h user/uvm_runtime.h
	$(NVCC) $(NVCCFLAGS) -c $< -o $@

$(TARGET_BIN): $(C_OBJS) $(CU_OBJS)
	$(CC) $(C_OBJS) $(CU_OBJS) -o $@ $(LDFLAGS)

# Clean all build artifacts
clean:
	$(MAKE) -C $(KDIR) M=$(PWD)/$(KMOD_DIR) clean
	rm -rf $(BUILD_DIR)

