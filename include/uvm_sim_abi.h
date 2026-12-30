#ifndef UVM_SIM_ABI_H
#define UVM_SIM_ABI_H

#ifdef __KERNEL__
#include <linux/types.h>
#include <linux/ioctl.h>
#else
#include <stdint.h>
#include <sys/ioctl.h>
#endif

#define UVM_DEV_NAME        "uvmsim"
#define UVM_DEV_PATH        "/dev/uvmsim"

#define UVM_PAGE_SIZE       4096ULL
#define UVM_MAX_PAGES       65536ULL   /* Max 256 MB virtual region (65536 * 4KB) */

/* Page residency states tracked across CPU <-> GPU */
enum uvm_page_state {
    UVM_PAGE_UNMAPPED      = 0,
    UVM_PAGE_HOST_RESIDENT = 1,
    UVM_PAGE_GPU_RESIDENT  = 2,
    UVM_PAGE_PINNED_ZERO_COPY = 3
};

/* Kernel-side page fault telemetry exported via ioctl */
struct uvm_kmd_stats {
    uint64_t total_minor_faults;
    uint64_t total_major_faults;
    uint64_t active_mapped_pages;
    uint64_t last_fault_pgoff;
    uint64_t last_fault_latency_ns;
};

#define UVM_IOC_MAGIC       'U'
#define UVM_IOC_GET_STATS   _IOR(UVM_IOC_MAGIC, 1, struct uvm_kmd_stats)
#define UVM_IOC_RESET_STATS _IO(UVM_IOC_MAGIC, 2)

#endif /* UVM_SIM_ABI_H */

