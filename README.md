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

## Picture 1: How Pages Move Between CPU and GPU

```mermaid
flowchart LR
    CPU["📚 Big Bookshelf (32 MB)<br/>CPU RAM<br/>Holds all the pages"]
    MGR["🚦 Smart Helper (C Code)<br/>Brings needed pages<br/>& puts old ones back"]
    GPU["⚡ Small Desk (8 MB)<br/>NVIDIA GPU<br/>Reads pages super fast"]
    ZC["📌 Shared Table (Zero-Copy)<br/>For pages both CPU & GPU<br/>need at the same time"]

    CPU <-->|"1. Pick 1 or 16 pages<br/>2. Return old pages"| MGR
    MGR <-->|"3. Put on desk to read"| GPU
    MGR -.->|"4. Pin fighting pages here"| ZC
```

---

## Picture 2: Step-by-Step Story When the GPU Wants a Page

```mermaid
flowchart TD
    START["🙋 GPU says: I need Page #5!"] --> CHECK{"Is Page #5 already<br/>on the 8 MB desk?"}
    CHECK -->|Yes!| FAST["🎉 Yay! Read it right away!"]
    CHECK -->|No, not here| BOUNCE{"Did CPU & GPU fight over<br/>Page #5 three times?"}
    BOUNCE -->|Yes, stop fighting!| LOCK["📌 Glue Page #5 to the Shared Table<br/>(Both can read it without moving it!)"]
    BOUNCE -->|No| FULL{"Is the 8 MB desk<br/>completely full?"}
    FULL -->|Yes, no room!| CLEAR["🧹 Put an old unused page<br/>back on the bookshelf"]
    FULL -->|No, plenty of room| COPY["🚚 Bring Page #5 from<br/>bookshelf to the desk"]
    CLEAR --> COPY
    COPY --> FAST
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
