#!/usr/bin/env bash
set -euo pipefail

echo "[1/4] Building kernel module and CUDA UVM runtime..."
make clean && make

echo "[2/4] Loading uvm_sim_kmd.ko..."
sudo insmod kmod/uvm_sim_kmd.ko
trap 'echo "[4/4] Unloading uvm_sim_kmd.ko..."; sudo rmmod uvm_sim_kmd 2>/dev/null || true' EXIT
sudo chmod 666 /dev/uvmsim

echo "[3/4] Running UVM Page Fault & Migration Benchmarks..."
./build/uvm_sim_bench

echo "--- Kernel dmesg VMA Lifecycle Logs ---"
sudo dmesg | grep "uvmsim:" | tail -n 10
