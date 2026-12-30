<div align="center">

# uvm-sim

**Linux Kernel VMA Page-Fault Driver & CUDA Unified Virtual Memory (UVM) Simulator**

[![Language](https://shields.io)]()
[![Kernel](https://shields.io)]()
[![CUDA](https://shields.io)]()
[![Architecture](https://shields.io)]()

*Run **32 MB** GPU workloads inside **8 MB** VRAM without OOM crashes — featuring lazy kernel page faults, Clock eviction, 64 KB spatial prefetching, and zero-copy thrash pinning.*

[Architecture](#architecture) • [How It Works](#how-it-works) • [Benchmarks](#benchmarks) • [Quick Start](#quick-start)

</div>

---

## Key Highlights

| **4x VRAM Oversubscription** | **-25.3% Execution Time** | **-90% PCIe Migrations** |
| :---: | :---: | :---: |
| Streams **32 MB** through an **8 MB** VRAM budget with zero OOM errors using Clock eviction. | Batching **64 KB** (16 pages) per miss amortizes CUDA stream sync overhead. | Promotes thrashing pages to `cudaHostAllocMapped` zero-copy host memory. |

---

## Architecture

`uvm-sim` splits responsibilities cleanly across **User Space**, the **Linux Kernel**, and **NVIDIA GPU Hardware**:

```mermaid
flowchart LR
    subgraph US["User Space (C11 Runtime)"]
        direction TB
        APP["Benchmark Workload<br/>(32 MB Virtual Region)"]
        MGR["UVM Migration Engine<br/>• Software Page Table (uvm_pte_t)<br/>• Clock (Second-Chance) Eviction<br/>• 64 KB Spatial Prefetcher<br/>• CPU↔GPU Thrash Detector"]
        APP --> MGR
    end

    subgraph KS["Linux Kernel (/dev/uvmsim)"]
        direction TB
        VMA["Custom vm_ops.fault()<br/>• Lazy 4 KB alloc_page()<br/>• cmpxchg Race Protection<br/>• ktime_get_ns() Latency"]
    end

    subgraph HW["NVIDIA GPU (CUDA)"]
        direction TB
        VRAM["8 MB VRAM Pool<br/>(cudaMemcpyAsync)"]
        ZC["Zero-Copy Pinned RAM<br/>(cudaHostAllocMapped)"]
    end

    MGR <-->|"mmap() & ioctl()"| VMA
    MGR <-->|"H2D / D2H DMA"| VRAM
    MGR -.->|"Thrash Promotion"| ZC
```

---

## How It Works

### 1. Lazy Kernel Page Faults (`kmod/uvm_sim_kmd.c`)
When userspace `mmap()`s `/dev/uvmsim`, **zero physical RAM** is allocated upfront. Touching any 4 KB page triggers `uvmsim_vma_fault()`, which allocates a physical page lazily via `alloc_page()`, guards against concurrent faults with `cmpxchg()`, and records nanosecond fault latency.

### 2. On-Demand Migration & Clock Eviction (`user/uvm_runtime.c`)
Each virtual page is tracked in a software page table (`uvm_pte_t`). On a GPU miss, the runtime migrates the 4 KB page over PCIe via `cudaMemcpyAsync`. When the 8 MB VRAM quota fills up, a **Clock (Second-Chance)** policy sweeps active frames, flushes dirty victims back to host RAM, and reclaims slots in `O(1)` amortized time.

### 3. Thrashing Mitigation & Spatial Prefetching
```mermaid
flowchart TD
    REQ["GPU Accesses 4 KB Page"] --> HIT{"Resident in VRAM<br/>or Zero-Copy?"}
    HIT -->|Yes| FAST["Fast Hit — Zero PCIe Traffic"]
    HIT -->|No: Page Fault| THRASH{"CPU↔GPU Bounces >= 3?"}
    THRASH -->|Yes: Thrashing| PIN["Lock in Zero-Copy Pinned RAM<br/>(Eliminates Future Copies)"]
    THRASH -->|No| FULL{"8 MB VRAM Full?"}
    FULL -->|Yes| EVICT["Clock Eviction: Write Dirty<br/>Victim Page Back to Host"]
    FULL -->|No| DMA["Migrate Page Host -> GPU<br/>(cudaMemcpyAsync)"]
    EVICT --> DMA
```

---

## Benchmarks

Evaluated on **Ubuntu 26.04 LTS** (`Linux 7.0.0-48-generic`) with **CUDA 12.4** on NVIDIA GPU hardware:

| Workload Scenario | Kernel Faults | GPU / CPU Faults | H2D / D2H Copies | Zero-Copy Pages | Stall Time | Total Time |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **1. 32 MB Scan / 8 MB VRAM (4 KB Demand)** | 8,192 | 8,192 / 0 | 8,192 / 6,144 | 0 | 97.22 ms | **138.17 ms** |
| **2. 32 MB Scan / 8 MB VRAM (64 KB Prefetch)** | 8,192 | 8,192 / 0 | 8,192 / 6,144 | 0 | 91.04 ms | **103.26 ms** |
| **3A. CPU↔GPU Thrashing (Pinning OFF)** | 16 | 160 / 160 | 160 / 160 | 0 | 2.05 ms | **2.46 ms** |
| **3B. CPU↔GPU Thrashing (Zero-Copy ON)** | 16 | 32 / 16 | **16 / 16** | **16** | **0.91 ms** | **1.56 ms** |

---

## Quick Start

### Prerequisites
```bash
sudo apt update
sudo apt install -y build-essential linux-headers-$(uname -r) nvidia-cuda-toolkit
```

### Build & Run One-Click Demo
```bash
git clone git@github.com:rupajietishere/uvm-page-fault-sim.git
cd uvm-page-fault-sim
./run_demo.sh
```
*`run_demo.sh` automatically compiles both the kernel module and CUDA binary, loads `uvm_sim_kmd.ko`, runs all 4 benchmarks, prints `dmesg` VMA lifecycle logs, and unloads the module on exit.*

---

## Repository Layout

```text
uvm-page-fault-sim/
├── Makefile              # Top-level build orchestrator (KMD + CUDA UMD)
├── run_demo.sh           # Automated build, insmod, benchmark & rmmod script
├── include/
│   └── uvm_sim_abi.h     # Shared ABI contract (ioctl commands, page states, stats)
├── kmod/
│   ├── Makefile          # Linux Kbuild configuration
│   └── uvm_sim_kmd.c     # /dev/uvmsim char device & custom vm_ops.fault handler
└── user/
    ├── main.c            # Benchmark driver (oversubscribed scans & thrashing)
    ├── uvm_runtime.h     # Software PTE definitions & migration APIs
    ├── uvm_runtime.c     # Clock eviction, 64 KB prefetcher & thrash detector
    └── gpu_kernels.cu    # CUDA streams, cudaMemcpyAsync & GPU compute kernel
```
