# uvm-page-fault-sim: Linux Kernel VMA Fault Tracker & CUDA UVM Migration Simulator

An end-to-end systems software prototype modeling **NVIDIA Unified Virtual Memory (UVM)** across the Linux kernel (`vm_operations_struct`) and CUDA Runtime API (`cudaMemcpyAsync`, `cudaHostAllocMapped`).

Designed to demonstrate VRAM oversubscription, on-demand 4KB page migration, Clock (Second-Chance) page replacement, spatial prefetching, and thrashing mitigation via PCIe zero-copy pinned host memory.

---

## System Architecture

```text
+-----------------------------------------------------------------------+

|  User-Space Benchmark & Page Table Manager (C11)                      |
|  - Software Page Table (uvm_pte_t): state, ref_bit, dirty_bit, bounce |
|  - Clock (Second-Chance) Eviction Policy for oversubscribed VRAM      |
|  - Spatial Prefetcher (4KB demand vs. 64KB contiguous batching)       |
|  - Thrashing Detector -> promotes hot pages to Zero-Copy Pinned RAM   |
+-----------------------------------+-----------------------------------+
                                    | mmap() / ioctl(UVM_IOC_GET_STATS)
                                    v
+-----------------------------------+-----------------------------------+

|  Linux Kernel Module: uvm_sim_kmd.ko (/dev/uvmsim)                    |
|  - Custom vm_operations_struct (.fault handler)                       |
|  - Lazy physical page allocation (alloc_page) + cmpxchg race guard    |
|  - Nanosecond fault latency tracking via ktime_get_ns()               |
+-----------------------------------+-----------------------------------+
                                    | PCIe DMA / Zero-Copy Mapping
                                    v
+-----------------------------------+-----------------------------------+

|  NVIDIA GPU Backend (CUDA C++ / Streams)                              |
|  - Async H2D / D2H page migration via cudaMemcpyAsync                 |
|  - Real GPU compute kernel executing on VRAM or mapped host pointers  |
+-----------------------------------------------------------------------+
```

---

## Verified Benchmark Results (Ubuntu 26.04 LTS | Linux 7.0 | NVIDIA RTX 5050)

| Workload Scenario | Kernel VMA Faults | GPU / CPU Faults | H2D / D2H Migrations | Zero-Copy Pinned | Migration Stall | Total Time |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **1. Oversubscribed VRAM (32MB/8MB) — 4KB Demand Paging** | 8,192 | 8,192 / 0 | 8,192 / 6,144 | 0 | 97.22 ms | **138.17 ms** |
| **2. Oversubscribed VRAM (32MB/8MB) — 64KB Prefetching** | 8,192 | 8,192 / 0 | 8,192 / 6,144 | 0 | 91.04 ms | **103.26 ms** |
| **3A. CPU↔GPU Thrashing Contention — Pinning OFF** | 16 | 160 / 160 | 160 / 160 | 0 | 2.05 ms | **2.46 ms** |
| **3B. CPU↔GPU Thrashing Contention — Zero-Copy Pinning ON** | 16 | 32 / 16 | 16 / 16 | **16** | **0.91 ms** | **1.56 ms** |

### Key Takeaways
1. **VRAM Oversubscription & Clock Eviction:** Streaming a 32 MB virtual dataset through an 8 MB VRAM quota triggers 8,192 kernel VMA major faults and 6,144 dirty writebacks without OOM errors.
2. **Spatial Prefetching:** Batching 16 contiguous pages (64 KB) per fault reduces total workload runtime by **25.3%**.
3. **Thrashing Mitigation:** Detecting CPU↔GPU ping-pong contention (`threshold = 3`) and promoting contended pages to `cudaHostAllocMapped` eliminates **90% of PCIe page migrations** and cuts migration stall latency by **55.6%**.

---

## Build & Run

```bash
# 1. Build kernel module and CUDA benchmark binary
make

# 2. Run automated demo (loads .ko, runs benchmarks, prints dmesg logs, unloads .ko)
./run_demo.sh
```
