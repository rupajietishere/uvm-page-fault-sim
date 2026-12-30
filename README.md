# uvm-page-fault-sim

**What does the name mean?**
* **UVM (Unified Virtual Memory):** One shared memory space for both the CPU and GPU so data moves automatically when needed.
* **Page Fault:** A friendly tap on the shoulder telling our program, *"Hey, the GPU needs a 4 KB page that isn't on its desk yet!"*
* **Sim (Simulator):** A clean Linux kernel and CUDA project that shows how real GPU drivers run big tasks inside small GPU memory without crashing.

---

## The Story (In Simple Words)

Imagine you have a **tiny study desk (8 MB GPU memory)**, and you want to read a **giant 32 MB storybook (data)** kept on a **big bookshelf (CPU RAM)**.

If you dump the entire 32 MB book onto your tiny 8 MB desk all at once, everything spills onto the floor and the program crashes (**Out-Of-Memory error**).

**`uvm-page-fault-sim` acts like a smart study helper:**
1. **Bring Only What You Need:** When the GPU asks for a page, the helper brings **just that 4 KB page** from the bookshelf to the desk.
2. **Make Room When Full:** When the 8 MB desk is full, the helper checks which page hasn't been used in a while and puts it back on the bookshelf.
3. **Grab a Bundle When Reading in Order:** If the GPU is reading pages one after another, the helper grabs **16 pages (64 KB) at once** so the GPU never sits around waiting.
4. **Stop Fighting Over the Same Page:** If the CPU and GPU keep snatching the same page back and forth, the helper glues that page onto a **Shared Table (Zero-Copy)** where both can read it at the same time—no more carrying it back and forth!

---

## Picture 1: How Pages Travel Between CPU and GPU

```mermaid
flowchart LR
    CPU["📚 Big Bookshelf (32 MB)<br/>CPU RAM<br/>Stores all the pages safely"]
    MGR["🚦 Smart Helper (C Code)<br/>Fetches needed pages<br/>& clears old space"]
    GPU["⚡ Tiny Fast Desk (8 MB)<br/>NVIDIA GPU<br/>Reads pages super fast"]
    ZC["📌 Shared Table (Zero-Copy)<br/>For hot pages both CPU & GPU<br/>need at the same time"]

    CPU <-->|"1. Bring 1 or 16 pages<br/>2. Return old pages"| MGR
    MGR <-->|"3. Place on desk to read"| GPU
    MGR -.->|"4. Lock fighting pages here"| ZC
```

---

## Picture 2: Step-by-Step When the GPU Asks for a Page

```mermaid
flowchart TD
    START["🙋 GPU says: I need Page #5!"] --> CHECK{"Is Page #5 already<br/>on the 8 MB desk?"}
    CHECK -->|Yes!| FAST["🎉 Read it right away! (Zero wait)"]
    CHECK -->|No, not here| BOUNCE{"Did CPU & GPU fight over<br/>Page #5 three times?"}
    BOUNCE -->|Yes, stop fighting!| LOCK["📌 Pin Page #5 to the Shared Table<br/>(Both read it without moving it!)"]
    BOUNCE -->|No| FULL{"Is the 8 MB desk<br/>completely full?"}
    FULL -->|Yes, no room!| CLEAR["🧹 Put an old unused page<br/>back on the bookshelf"]
    FULL -->|No, plenty of room| COPY["🚚 Copy Page #5 from<br/>bookshelf to the desk"]
    CLEAR --> COPY
    COPY --> FAST
```

---

## What We Tested (Real Results)

We ran 4 real tests on an **NVIDIA GPU** under **Ubuntu Linux** to see how much faster and smarter our helper is:

| Test Scenario | What Happened | Page Copies | Time Taken |
| :--- | :--- | :---: | :---: |
| **1. One Page at a Time (4 KB)** | Read 32 MB on an 8 MB desk, carrying 1 page per trip | 14,336 | **138.17 ms** |
| **2. Bundle of 16 Pages (64 KB)** | Grabbed 16 pages per trip (**25% faster!**) | 14,336 | **103.26 ms** |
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
