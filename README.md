# uvm-sim: CUDA UVM & Kernel Fault Simulator

`uvm-sim` is a lightweight Linux & CUDA systems project in **C** that shows how a GPU runs workloads **larger than its physical VRAM** without crashing.

Normally, if a GPU has **8 MB** of VRAM and a program needs **32 MB** of data, it fails with an Out-Of-Memory (`OOM`) error. `uvm-sim` solves this by catching page faults on the fly, moving only the needed **4 KB** memory pages between CPU RAM and GPU VRAM, evicting old pages when VRAM fills up, and locking hot pages in zero-copy memory when CPU and GPU fight over the same data.

---

## Visual Architecture (How Data Moves)

```mermaid
flowchart LR
    A["1. Workload<br/>(32 MB Data vs 8 MB VRAM)"] -->|Reads/Writes| B["2. UVM Manager (C)<br/>Page Table + Clock Eviction<br/>+ 64 KB Prefetcher"]
    B -->|mmap / ioctl| C["3. Linux Kernel Module<br/>/dev/uvmsim<br/>vm_ops.fault()"]
    B -->|cudaMemcpyAsync| D["4. NVIDIA GPU (CUDA)<br/>VRAM Pool +<br/>Zero-Copy Pinned RAM"]
    D -.->|Evict Dirty Pages| B
```

---

## How It Works (In 4 Simple Steps)

1. **Lazy Memory in Linux Kernel (`kmod/uvm_sim_kmd.c`):**
   When the program maps `/dev/uvmsim`, the kernel allocates **zero physical RAM** upfront. The first time a 4 KB page is touched, our custom `vm_ops.fault` handler (`uvmsim_vma_fault`) catches the page fault, allocates a physical page on demand, and logs the exact nanosecond latency.
2. **On-Demand GPU Migration (`user/uvm_runtime.c`):**
   When the GPU needs a page that is currently in CPU RAM, `uvm-sim` copies that 4 KB page over PCIe using `cudaMemcpyAsync` and updates its software page table.
3. **Smart Eviction & Prefetching:**
   * **Clock (Second-Chance) Eviction:** When the 8 MB VRAM quota is full, `uvm-sim` finds an unused page, writes it back to CPU RAM if modified, and frees the slot.
   * **64 KB Spatial Prefetching:** Instead of fetching 4 KB one page at a time during sequential scans, it fetches **16 pages (64 KB)** together—making execution **25.3% faster**.
4. **Stopping CPU↔GPU Thrashing (Zero-Copy Pinning):**
   If the CPU and GPU keep bouncing the same page back and forth, copying it repeatedly wastes PCIe bandwidth. After 3 bounces, `uvm-sim` locks that page in **Zero-Copy Pinned Host Memory (`cudaHostAllocMapped`)** so both CPU and GPU can access it directly without any more copies.

```mermaid
flowchart TD
    F["GPU Needs 4 KB Page"] --> Q{"In VRAM or<br/>Zero-Copy?"}
    Q -->|Yes| H["Fast Hit (No Copy)"]
    Q -->|No: Page Fault| T{"Bounced >= 3 Times?"}
    T -->|Yes: Thrashing!| P["Lock in Zero-Copy Pinned RAM<br/>(cudaHostAllocMapped)"]
    T -->|No| V{"Is VRAM Full?"}
    V -->|Yes| E["Clock Eviction: Write Dirty<br/>Victim Page Back to CPU"]
    V -->|No| M["Copy Page CPU -> GPU<br/>(cudaMemcpyAsync)"]
    E --> M
```

---

## Verified Benchmark Results (Linux 7.0 | NVIDIA GPU)

| Test Scenario | Kernel Faults | GPU / CPU Faults | CPU↔GPU Copies | Zero-Copy Pinned | Stall Time | Total Time |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **1. 32 MB Scan on 8 MB VRAM (4 KB Demand)** | 8,192 | 8,192 / 0 | 14,336 | 0 | 97.22 ms | **138.17 ms** |
| **2. 32 MB Scan on 8 MB VRAM (64 KB Prefetch)** | 8,192 | 8,192 / 0 | 14,336 | 0 | 91.04 ms | **103.26 ms** |
| **3A. CPU↔GPU Thrashing (Pinning OFF)** | 16 | 160 / 160 | 320 | 0 | 2.05 ms | **2.46 ms** |
| **3B. CPU↔GPU Thrashing (Zero-Copy ON)** | 16 | 32 / 16 | **32** | **16** | **0.91 ms** | **1.56 ms** |

### What These Numbers Show
* **4x VRAM Oversubscription:** Runs a **32 MB** GPU workload inside an **8 MB** VRAM limit cleanly with zero OOM errors.
* **25.3% Speedup:** 64 KB batch prefetching cuts runtime from **138.17 ms** to **103.26 ms**.
* **90% Fewer PCIe Copies:** Zero-copy pinning cuts thrashing page migrations from **320** down to **32**.

---

## Quick Start

### 1. Install Dependencies (Ubuntu 24.04 / 26.04 LTS)
```bash
sudo apt update
sudo apt install -y build-essential linux-headers-$(uname -r) nvidia-cuda-toolkit
```

### 2. Build & Run
```bash
git clone git@github.com:rupajietishere/uvm-page-fault-sim.git
cd uvm-page-fault-sim
./run_demo.sh
```

---

## Project Files

```text
uvm-page-fault-sim/
├── Makefile              # Builds kernel module (.ko) and CUDA benchmark binary
├── run_demo.sh           # One-click script: builds, loads .ko, runs tests, unloads .ko
├── include/
│   └── uvm_sim_abi.h     # Shared structs & ioctl definitions (Kernel <-> User)
├── kmod/
│   ├── Makefile          # Linux kernel Kbuild file
│   └── uvm_sim_kmd.c     # /dev/uvmsim char driver & custom vm_ops.fault handler
└── user/
    ├── main.c            # Runs oversubscribed scan & thrashing benchmarks
    ├── uvm_runtime.h     # Software page table & migration APIs
    ├── uvm_runtime.c     # Clock eviction, 64 KB prefetcher & thrash detector
    └── gpu_kernels.cu    # CUDA streams, cudaMemcpyAsync & GPU compute kernel
```
