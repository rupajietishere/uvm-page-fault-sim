# uvm-page-fault-sim

**What does the name mean?**
* **UVM (Unified Virtual Memory):** Lets the CPU and GPU share one memory space so data moves automatically when needed.
* **Page Fault:** A quick signal telling our program, *"Hey, the GPU needs a page that isn't on its desk yet!"*
* **Sim (Simulator):** A clean Linux kernel and CUDA project showing how a GPU handles big data inside small GPU memory without crashing.

---

## The Story (In Simple Words)

Imagine you have a **big bookshelf** filled with **100 storybooks**, and you want to read them at a **tiny study desk** that can only hold **25 books** at a time.

If you try to dump all **100 books** onto your tiny desk at once, the desk overflows, books fall everywhere, and everything stops!

**How does a smart helper solve this?**
1. **Bring Only What You Need:** Instead of dumping all 100 books, the helper brings **just 1 book** from the shelf when you ask to read it.
2. **Make Room When Full:** When your desk has 25 books and you ask for a new one, the helper picks an **old book you haven't touched in a while** and puts it back on the shelf.
3. **Grab a Small Stack When Reading in Order:** If you are reading books #1, #2, #3 in order, the helper grabs a **stack of 16 books at once** so you never have to wait.
4. **Stop Fighting Over the Same Book:** If **two friends (CPU and GPU)** keep snatching the same book back and forth between the shelf and the desk, the helper puts that book on a **Shared Middle Table** so both can read it right there without carrying it back and forth!

---

## How This Maps to a Real Computer

| In Our Story | In This Project (Real Hardware) |
| :--- | :--- |
| **Big Bookshelf (100 books)** | **CPU RAM (32 MB)** — Holds the full dataset in Linux kernel memory (`/dev/uvmsim`) |
| **Tiny Study Desk (25 books)** | **NVIDIA GPU VRAM (8 MB)** — Fast GPU memory, 4x smaller than the data |
| **1 Book / Stack of 16 Books** | **1 Memory Page (4 KB) / Batch of 16 Pages (64 KB)** |
| **Shared Middle Table** | **Zero-Copy Pinned RAM (`cudaHostAllocMapped`)** — Shared over PCIe without copying |

---

## Picture 1: How Pages Travel Between CPU and GPU

```mermaid
flowchart LR
    CPU["📚 Big Bookshelf<br/>CPU RAM (32 MB)"]
    MGR["🚦 Smart Helper<br/>UVM Manager (C)"]
    GPU["⚡ Tiny Study Desk<br/>NVIDIA GPU (8 MB)"]
    ZC["📌 Shared Middle Table<br/>Zero-Copy Pinned RAM"]

    CPU -->|"1. Send needed page"| MGR
    MGR -->|"2. Return old page"| CPU
    MGR -->|"3. Load onto GPU"| GPU
    MGR -.->|"4. Lock shared page"| ZC
```

---

## Picture 2: Step-by-Step When the GPU Wants a Page

```mermaid
flowchart TD
    START["🙋 GPU says: I need Page #5!"] --> CHECK{"Is Page #5 already<br/>on the GPU desk?"}
    CHECK -->|Yes!| FAST["🎉 Read it right away! (Zero wait)"]
    CHECK -->|No, not here| BOUNCE{"Did CPU & GPU fight over<br/>Page #5 three times?"}
    BOUNCE -->|Yes, stop fighting!| LOCK["📌 Put Page #5 on the Shared Table<br/>(Both read it without moving it!)"]
    BOUNCE -->|No| FULL{"Is the 8 MB GPU desk<br/>completely full?"}
    FULL -->|Yes, no room!| CLEAR["🧹 Put an old unused page<br/>back on the CPU shelf"]
    FULL -->|No, plenty of room| COPY["🚚 Copy Page #5 from<br/>CPU shelf to GPU desk"]
    CLEAR --> COPY
    COPY --> FAST
```

---

## What We Tested (Real Results)

We ran 4 real tests on an **NVIDIA GPU** under **Ubuntu Linux** to see how fast our helper works:

| Test Scenario | What Happened | Page Copies | Time Taken |
| :--- | :--- | :---: | :---: |
| **1. One Page at a Time (4 KB)** | Read 32 MB on an 8 MB desk, carrying 1 page per trip | 14,336 | **138.17 ms** |
| **2. Stack of 16 Pages (64 KB)** | Grabbed 16 pages per trip (**25% faster!**) | 14,336 | **103.26 ms** |
| **3. CPU & GPU Fighting (OFF)** | Both kept snatching the same 16 pages back and forth | 320 | **2.46 ms** |
| **4. CPU & GPU Fighting (Zero-Copy ON)** | Locked those 16 pages on the Shared Table (**90% fewer copies!**) | **32** | **1.56 ms** |

---

## Run It on Your Machine

### 1. Install Tools (Ubuntu)
```bash
sudo apt update
sudo apt install -y build-essential linux-headers-$(uname -r) nvidia-cuda-toolkit
```

### 2. Clone & Run the One-Click Demo
```bash
git clone git@github.com:rupajietishere/uvm-page-fault-sim.git
cd uvm-page-fault-sim
./run_demo.sh
```

---

## What Each File Does

```text
uvm-page-fault-sim/
├── run_demo.sh           # One-click script to build, run tests, and clean up
├── Makefile              # Builds both the Linux kernel driver and CUDA program
├── include/
│   └── uvm_sim_abi.h     # Shared rules connecting the kernel driver and user app
├── kmod/
│   └── uvm_sim_kmd.c     # Linux kernel driver (/dev/uvmsim) that catches page faults
└── user/
    ├── main.c            # Runs the 4 benchmark tests
    ├── uvm_runtime.c     # Smart helper: moves pages, frees VRAM, and stops fighting
    └── gpu_kernels.cu    # Runs real CUDA compute work on the NVIDIA GPU
```

---

## License

Licensed under the MIT License.
