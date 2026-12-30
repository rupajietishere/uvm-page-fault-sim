# uvm-page-fault-sim

**What does the name mean?**
* **UVM (Unified Virtual Memory):** Lets the CPU and GPU share one memory space so data moves automatically when needed.
* **Page Fault:** The signal triggered when the GPU looks for a 4 KB memory page that is not in its memory yet.
* **Sim (Simulator):** A clean Linux kernel + CUDA prototype that simulates how real GPU drivers handle tight VRAM without crashing.

---

## The Problem (In Simple Words)

Imagine you have a **small desk (8 MB GPU memory)**, and you need to read a **big 32 MB book (data)** kept on a **bookshelf (CPU RAM)**.

If you try to put the whole 32 MB book onto the small 8 MB desk at once, everything falls off and the program crashes (**Out-Of-Memory error**).

**`uvm-page-fault-sim` solves this smartly:**
1. It brings **only one small page (4 KB)** from the bookshelf to the desk right when the GPU asks for it.
2. When the 8 MB desk gets full, it puts an **old, unused page** back on the bookshelf to make space.
3. For reading pages in order, it grabs **16 pages (64 KB) at once** so the GPU does not have to keep waiting.
4. If the CPU and GPU keep snatching the same page back and forth, it **locks that page in a shared spot (Zero-Copy)** so both can read it without moving it again.

---

## Picture: How Pages Move Between CPU and GPU

```mermaid
flowchart LR
    CPU["📚 CPU RAM (32 MB)<br/>Big Bookshelf<br/>(Linux Kernel /dev/uvmsim)"]
    MGR["🧠 UVM Manager (C)<br/>Moves 4 KB Pages<br/>& Frees Old Space"]
    GPU["⚡ NVIDIA GPU (8 MB)<br/>Small Fast Desk<br/>(CUDA VRAM)"]
    ZC["📌 Shared Zero-Copy Spot<br/>For Hot Pages Both Use"]

    CPU <-->|"1. Bring Needed Page<br/>& Return Old Page"| MGR
    MGR <-->|"2. Fast GPU Work"| GPU
    MGR -.->|"3. Lock Bouncing Pages"| ZC
```

---

## Picture: What Happens When the GPU Needs a Page?

```mermaid
flowchart TD
    START["GPU asks for a 4 KB page"] --> CHECK{"Is it already on the<br/>8 MB GPU desk?"}
    CHECK -->|Yes| FAST["✅ Use it right away!"]
    CHECK -->|No| BOUNCE{"Did CPU & GPU fight over<br/>this page 3+ times?"}
    BOUNCE -->|Yes| LOCK["📌 Lock in Zero-Copy memory<br/>(Stop moving it back and forth)"]
    BOUNCE -->|No| FULL{"Is the 8 MB GPU desk full?"}
    FULL -->|Yes| CLEAR["🧹 Send an old page back to CPU"]
    FULL -->|No| COPY["🚚 Copy the 4 KB page to GPU"]
    CLEAR --> COPY
```

---

## What We Tested (Real Results)

We tested 4 scenarios on a real **NVIDIA GPU** running **Ubuntu Linux**:

| Test | What Happened | Copies Made | Time Taken |
| :--- | :--- | :---: | :---: |
| **1. One Page at a Time (4 KB)** | Moved 32 MB through 8 MB VRAM, 1 page per trip | 14,336 | **138.17 ms** |
| **2. 16 Pages at a Time (64 KB)** | Grabbed 16 pages per trip (**25% faster**) | 14,336 | **103.26 ms** |
| **3. CPU & GPU Fighting (OFF)** | Same 16 pages bounced back and forth 10 times | 320 | **2.46 ms** |
| **4. CPU & GPU Fighting (Zero-Copy ON)** | Locked those 16 pages (**90% fewer copies**) | **32** | **1.56 ms** |

---

## How to Run It Yourself

### 1. Install Tools (Ubuntu)
```bash
sudo apt update
sudo apt install -y build-essential linux-headers-$(uname -r) nvidia-cuda-toolkit
```

### 2. Download & Run
```bash
git clone git@github.com:rupajietishere/uvm-page-fault-sim.git
cd uvm-page-fault-sim
./run_demo.sh
```

---

## Folder Guide

```text
uvm-page-fault-sim/
├── run_demo.sh           # One-click script to build and run everything
├── Makefile              # Builds the Linux kernel driver and CUDA program
├── include/
│   └── uvm_sim_abi.h     # Shared rules between kernel and user program
├── kmod/
│   └── uvm_sim_kmd.c     # Linux kernel driver (/dev/uvmsim) that catches page faults
└── user/
    ├── main.c            # Runs the 4 benchmark tests
    ├── uvm_runtime.c     # Moves pages, clears full VRAM, and stops thrashing
    └── gpu_kernels.cu    # Runs real CUDA code on the NVIDIA GPU
```

---

## License

Licensed under the MIT License.
