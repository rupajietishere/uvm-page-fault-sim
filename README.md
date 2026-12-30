# uvm-page-fault-sim: Linux Kernel VMA Fault Tracker & CUDA UVM Simulator

`uvm-page-fault-sim` is an end-to-end systems software prototype written in **C11**, **Linux Kernel C**, and **CUDA** that demonstrates how **Unified Virtual Memory (UVM)** handles GPU memory oversubscription, on-demand page migration, eviction, and thrashing.

Imagine running a GPU workload that needs **32 MB** of data, but the GPU only has **8 MB** of available VRAM. Instead of crashing with an Out-Of-Memory (`OOM`) error, `uvm-page-fault-sim` intercepts virtual memory faults across the Linux kernel and userspace, migrates active 4 KB pages over PCIe on demand, evicts cold pages back to host RAM using a Clock (Second-Chance) algorithm, and pins thrashing pages into zero-copy host memory.

---

## How It Works

1. **Lazy Virtual Memory & Kernel Page Faults (`kmod/uvm_sim_kmd.c`):**
   When userspace `mmap()`s `/dev/uvmsim`, zero physical RAM is allocated upfront. The moment a page is touched, the Linux kernel triggers our custom `vm_operations_struct.fault` handler (`uvmsim_vma_fault`), which lazily allocates a 4 KB page (`alloc_page`), guards against concurrent faults using `cmpxchg`, and records exact nanosecond fault latency via `ktime_get_ns()`.
2. **Software Page Table & On-Demand Migration (`user/uvm_runtime.c`):**
   Each 4 KB virtual page is tracked in a software page table (`uvm_pte_t`) with residency state (`UNMAPPED`, `HOST_RESIDENT`, `GPU_RESIDENT`, `PINNED_ZERO_COPY`), reference bits, dirty bits, and CPU↔GPU bounce counters. Missing pages are migrated asynchronously to GPU VRAM over CUDA streams (`cudaMemcpyAsync`).
3. **VRAM Oversubscription & Clock Eviction:**
   When the artificial VRAM quota fills up, a **Clock (Second-Chance)** eviction policy sweeps active VRAM frames—clearing reference bits on recently used pages and writing dirty victim pages back to host RAM (`Device-to-Host`) to free slots for incoming faults.
4. **Spatial Prefetching (4 KB vs. 64 KB Batching):**
   For sequential GPU scans, faulting in 16 contiguous pages (64 KB) per miss amortizes stream synchronization and launch overhead, cutting total execution time by **25.3%**.
5. **Thrashing Detection & Zero-Copy Pinned Memory:**
   When the CPU and GPU repeatedly fight over the same pages (ping-ponging back and forth), migrating pages across PCIe wastes bandwidth. Once a page crosses the bounce threshold, `uvm-page-fault-sim` promotes it to page-locked zero-copy host memory (`cudaHostAllocMapped`), letting both CPU and GPU access it directly over PCIe without further migrations.

---

## System Architecture

```text
1. User Workload          2. UVM Page Manager          3. Linux Kernel VMA          4. NVIDIA GPU (CUDA)
───────────────────       ────────────────────         ─────────────────────        ────────────────────
Sequential Scan /   ───▶  uvm_runtime.c          ───▶  /dev/uvmsim            ───▶  gpu_kernels.cu
CPU↔GPU Thrash            - Software Page Table        - vm_ops.fault handler       - cudaMemcpyAsync
                          - Clock LRU Eviction         - Lazy alloc_page()          - Zero-Copy Mapped
                          - 64KB Prefetcher            - ktime_get_ns() stats       - Compute Kernel
                          - Thrash -> Zero-Copy
```

---

## Design Trade-Offs

| Decision | Benefit | Trade-Off |
| :--- | :--- | :--- |
| **Lazy Kernel `vm_ops.fault` Allocation** | Zero upfront physical RAM footprint; tracks exact kernel fault latency per page. | Incurs minor/major page fault overhead on first touch compared to pre-faulted buffers. |
| **Clock (Second-Chance) Eviction** | `O(1)` amortized victim selection without maintaining heavy doubly-linked LRU lists on every hit. | Approximates true LRU; may take up to one full circular sweep when all reference bits are set. |
| **64 KB Spatial Prefetching** | Cuts sequential scan runtime by **25.3%** by amortizing synchronization overhead. | Can cause memory bandwidth waste (prefetch pollution) on purely random-access workloads. |
| **Thrash Promotion to `cudaHostAllocMapped`** | Eliminates **90%** of PCIe page migrations under heavy CPU↔GPU contention. | Pinned memory reduces pageable host RAM available to the OS; uncached PCIe reads have lower peak bandwidth than VRAM. |

---

## Verified Benchmark Results (Ubuntu 26.04 LTS | Linux 7.0 | NVIDIA GPU)

We evaluated four scenarios on real NVIDIA GPU hardware to measure fault counts, PCIe page migrations, and stall latency:

| Workload Scenario | Kernel VMA Faults | GPU / CPU Faults | H2D / D2H Migrations | Zero-Copy Pinned | Migration Stall | Total Time |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **1. Oversubscribed VRAM (32MB/8MB) — 4KB Demand Paging** | 8,192 | 8,192 / 0 | 8,192 / 6,144 | 0 | 97.22 ms | **138.17 ms** |
| **2. Oversubscribed VRAM (32MB/8MB) — 64KB Prefetching** | 8,192 | 8,192 / 0 | 8,192 / 6,144 | 0 | 91.04 ms | **103.26 ms** |
| **3A. CPU↔GPU Thrashing Contention — Pinning OFF** | 16 | 160 / 160 | 160 / 160 | 0 | 2.05 ms | **2.46 ms** |
| **3B. CPU↔GPU Thrashing Contention — Zero-Copy Pinning ON** | 16 | 32 / 16 | 16 / 16 | **16** | **0.91 ms** | **1.56 ms** |

### Key Takeaways
* **4x VRAM Oversubscription Without OOM:** Streaming **32 MB** through an **8 MB** VRAM quota cleanly handles **8,192** kernel VMA major faults and **6,144** dirty writebacks.
* **25.3% Faster Execution with Spatial Prefetching:** Batching 64 KB per fault reduces total workload runtime from **138.17 ms** down to **103.26 ms**.
* **90% Fewer Migrations Under Thrashing:** Promoting 16 contended pages to zero-copy pinned memory drops total H2D/D2H migrations from **320** down to **32** and cuts migration stall time by **55.6%**.

---

## Repository Structure

```text
uvm-page-fault-sim/
├── Makefile                 # Builds both out-of-tree KMD (.ko) and CUDA userspace binary
├── run_demo.sh              # One-click script: builds, loads .ko, runs benchmarks, unloads .ko
├── include/
│   └── uvm_sim_abi.h        # Shared ABI contract (ioctl commands, page states, telemetry structs)
├── kmod/
│   ├── Makefile             # Linux Kbuild configuration
│   └── uvm_sim_kmd.c        # Character device (/dev/uvmsim) & custom vm_ops.fault handler
└── user/
    ├── main.c               # Benchmark runner (oversubscribed scans & thrashing workloads)
    ├── uvm_runtime.h        # Software PTE metadata, Clock eviction & migration APIs
    ├── uvm_runtime.c        # Page fault engine, Clock eviction, prefetcher & thrash detector
    └── gpu_kernels.cu       # CUDA streams, cudaMemcpyAsync DMA & GPU compute kernels
```

---

## Build & Run

### 1. Prerequisites (Ubuntu 24.04 / 26.04 LTS)
```bash
sudo apt update
sudo apt install -y build-essential linux-headers-$(uname -r) nvidia-cuda-toolkit
```

### 2. Clone, Build & Run Automated Demo
```bash
git clone git@github.com:rupajietishere/uvm-page-fault-sim.git
cd uvm-page-fault-sim
./run_demo.sh
```

### 3. Sample Execution Output
```text
============================================================
 BENCHMARK: 3B. CPU<->GPU Thrashing Contention - Zero-Copy Pinning ON
============================================================
 Dataset / VRAM Quota    : 4 MB / 2 MB
 Prefetch Batch Size     : 1 pages (4 KB)
 Thrashing Mitigation    : ENABLED (threshold=3)
------------------------------------------------------------
 Kernel VMA Major Faults : 16 (last latency: 172 ns)
 GPU Page Faults         : 32
 CPU Page Faults         : 16
 Pages Migrated (H2D)    : 16
 Pages Evicted  (D2H)    : 16
 Zero-Copy Pinned Pages  : 16
 Migration Stall Time    : 0.91 ms
 Total Workload Time     : 1.56 ms
============================================================
```

## License
MIT License — Built as an independent systems programming portfolio project.
