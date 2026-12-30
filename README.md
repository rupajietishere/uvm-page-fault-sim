# uvm-sim: CUDA UVM & Kernel Fault Simulator

> **Run 32 MB GPU workloads inside 8 MB VRAM without OOM crashes** — using a custom Linux kernel page-fault driver (`/dev/uvmsim`) and a CUDA Unified Virtual Memory (UVM) migration engine in **C**.

[![Platform](https://shields.io)]()
[![Language](https://shields.io)]()
[![GPU](https://shields.io)]()

---

## Why This Exists
When a GPU program needs more memory than the GPU has (VRAM oversubscription), standard allocations crash with **Out-Of-Memory (`OOM`)**.

`uvm-sim` solves this across the **Linux Kernel** and **CUDA Runtime**:
- **Catches page faults lazily** in the kernel (`vm_ops.fault`) so RAM is allocated only when touched.
- **Moves 4 KB pages on demand** between CPU RAM and GPU VRAM via `cudaMemcpyAsync`.
- **Evicts cold pages** using a **Clock (Second-Chance)** algorithm when VRAM fills up.
- **Stops CPU↔GPU thrashing** by locking hot bouncing pages into **Zero-Copy Pinned RAM**.

---

## System Overview

```mermaid
flowchart LR
    subgraph UserSpace["User Space (C11 Runtime)"]
        W["Workload<br/>(32 MB Data)"] --> M["UVM Page Manager<br/>• Software Page Table<br/>• Clock Eviction<br/>• 64 KB Prefetcher<br/>• Thrash Detector"]
    end

    subgraph KernelSpace["Linux Kernel"]
        K["/dev/uvmsim<br/>vm_ops.fault()<br/>Lazy 4 KB Alloc"]
    end

    subgraph Hardware["NVIDIA GPU"]
        G["CUDA Engine<br/>• 8 MB VRAM Pool<br/>• Zero-Copy Pinned RAM"]
    end

    M <-->|mmap & ioctl| K
    M <-->|cudaMemcpyAsync| G
```

---

## Page Fault & Thrashing Decision Flow

```mermaid
flowchart TD
    A["GPU Needs 4 KB Page"] --> B{"Already in VRAM<br/>or Zero-Copy?"}
    B -->|Yes| C["Fast Hit (0 Copies)"]
    B -->|No: Fault| D{"Bounced >= 3 Times?"}
    D -->|Yes: Thrashing| E["Promote to Zero-Copy Pinned RAM<br/>(cudaHostAllocMapped)"]
    D -->|No| F{"Is 8 MB VRAM Full?"}
    F -->|Yes| G["Clock Eviction:<br/>Flush Dirty Victim to CPU"]
    F -->|No| H["Migrate Page CPU -> GPU<br/>(cudaMemcpyAsync)"]
    G --> H
```

---

## Key Features & Design Trade-Offs

| Feature | How It Works | Trade-Off |
| :--- | :--- | :--- |
| **Lazy Kernel Faults** | Custom `vm_ops.fault` allocates 4 KB pages via `alloc_page()` on first touch and tracks nanosecond latency. | First-touch fault latency (~120–580 ns) vs. zero upfront RAM waste. |
| **Clock Eviction** | Sweeps circular VRAM frame table with reference & dirty bits to evict cold pages in `O(1)` amortized time. | Approximates true LRU without per-hit linked-list locking. |
| **64 KB Spatial Prefetch** | Fetches 16 contiguous pages per miss on sequential scans, cutting runtime by **25.3%**. | Higher bandwidth usage if access pattern is purely random. |
| **Zero-Copy Pinning** | Promotes pages bouncing ≥ 3 times to `cudaHostAllocMapped`, cutting PCIe migrations by **90%**. | Pinned pages cannot be swapped out by the Linux kernel. |

---

## Benchmark Results (Linux 7.0 | NVIDIA GPU)

| Scenario | Kernel Faults | GPU / CPU Faults | Total Copies | Zero-Copy Pages | Stall Time | Total Time |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **1. 32 MB Scan on 8 MB VRAM (4 KB Demand)** | 8,192 | 8,192 / 0 | 14,336 | 0 | 97.22 ms | **138.17 ms** |
| **2. 32 MB Scan on 8 MB VRAM (64 KB Prefetch)** | 8,192 | 8,192 / 0 | 14,336 | 0 | 91.04 ms | **103.26 ms** |
| **3A. CPU↔GPU Thrashing (Pinning OFF)** | 16 | 160 / 160 | 320 | 0 | 2.05 ms | **2.46 ms** |
| **3B. CPU↔GPU Thrashing (Zero-Copy ON)** | 16 | 32 / 16 | **32** | **16** | **0.91 ms** | **1.56 ms** |

---

## Quick Start

```bash
# 1. Install dependencies (Ubuntu 24.04 / 26.04 LTS)
sudo apt update && sudo apt install -y build-essential linux-headers-$(uname -r) nvidia-cuda-toolkit

# 2. Clone and run one-click demo (builds, loads .ko, runs tests, unloads .ko)
git clone git@github.com:rupajietishere/uvm-page-fault-sim.git
cd uvm-page-fault-sim
./run_demo.sh
```

---

## Code Map

```text
uvm-page-fault-sim/
├── Makefile              # Top-level build (Kernel Module + CUDA Runtime)
├── run_demo.sh           # Automated build, insmod, benchmark & rmmod runner
├── include/
│   └── uvm_sim_abi.h     # Shared ABI structs & ioctl definitions
├── kmod/
│   ├── Makefile          # Linux Kbuild rules
│   └── uvm_sim_kmd.c     # /dev/uvmsim char driver & vm_ops.fault handler
└── user/
    ├── main.c            # Benchmark workloads (oversubscription & thrashing)
    ├── uvm_runtime.h     # Page table & migration APIs
    ├── uvm_runtime.c     # Clock eviction, prefetcher & thrash detector
    └── gpu_kernels.cu    # CUDA streams, cudaMemcpyAsync & GPU compute kernel
```
