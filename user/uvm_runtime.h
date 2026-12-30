#ifndef UVM_RUNTIME_H
#define UVM_RUNTIME_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "uvm_sim_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Per-4KB virtual page metadata (Software Page Table Entry) */
typedef struct {
    enum uvm_page_state state;
    uint64_t gpu_slot;          /* Slot index in simulated VRAM pool (if GPU_RESIDENT) */
    uint32_t ref_bit;           /* Clock (Second-Chance) eviction reference bit */
    uint32_t dirty_bit;         /* Tracks if GPU modified this page */
    uint32_t ping_pong_count;   /* Thrashing detector: CPU <-> GPU bounce counter */
    void    *pinned_host_ptr;   /* Non-NULL if promoted to Zero-Copy Pinned Memory */
} uvm_pte_t;

/* Runtime policy configuration */
typedef struct {
    size_t   total_pages;           /* Total virtual dataset pages (e.g., 16384 = 64 MB) */
    size_t   vram_quota_pages;      /* Artificial VRAM budget (e.g., 4096 = 16 MB) */
    size_t   prefetch_batch_pages;  /* 1 = pure demand paging, 16 = 64KB spatial prefetch */
    uint32_t thrash_threshold;      /* Bounce count before pinning to zero-copy host RAM */
    bool     enable_thrash_pinning; /* Toggle thrashing mitigation */
} uvm_config_t;

/* Runtime telemetry & performance metrics */
typedef struct {
    uint64_t gpu_page_faults;
    uint64_t cpu_page_faults;
    uint64_t pages_migrated_h2d;
    uint64_t pages_evicted_d2h;
    uint64_t pages_pinned_zerocopy;
    double   total_exec_ms;
    double   migration_stall_ms;
} uvm_metrics_t;

typedef struct {
    int            kmd_fd;
    uint8_t       *vma_base;        /* mmap'd region backed by /dev/uvmsim */
    size_t         vma_bytes;
    uvm_config_t   cfg;
    uvm_pte_t     *page_table;

    /* Simulated VRAM slot tracking (Clock / Second-Chance LRU) */
    int64_t       *vram_slot_to_vpn; /* Maps VRAM frame -> Virtual Page Number (-1 if free) */
    size_t         vram_used_slots;
    size_t         clock_hand;

    /* GPU device memory & stream handles */
    uint8_t       *d_vram_pool;
    void          *cuda_stream;

    uvm_metrics_t  metrics;
} uvm_context_t;

/* Lifecycle & Migration API */
int  uvm_init(uvm_context_t *ctx, const uvm_config_t *cfg);
void uvm_destroy(uvm_context_t *ctx);

/* Fault handlers & Accessors */
int  uvm_gpu_access_range(uvm_context_t *ctx, size_t start_page, size_t num_pages, uint8_t add_val);
int  uvm_cpu_access_page(uvm_context_t *ctx, size_t vpn, uint8_t xor_val);
void uvm_print_report(const char *label, const uvm_context_t *ctx);

/* CUDA Backend Hooks (Implemented in gpu_kernels.cu) */
int  gpu_backend_init(uint8_t **d_vram_pool, size_t vram_bytes, void **stream_out);
void gpu_backend_destroy(uint8_t *d_vram_pool, void *stream);
int  gpu_alloc_pinned_page(void **host_ptr, size_t bytes);
void gpu_free_pinned_page(void *host_ptr);
int  gpu_migrate_h2d_async(uint8_t *dst_gpu, const uint8_t *src_host, size_t bytes, void *stream);
int  gpu_migrate_d2h_async(uint8_t *dst_host, const uint8_t *src_gpu, size_t bytes, void *stream);
int  gpu_launch_compute_kernel(uint8_t *d_page_ptr, size_t bytes, uint8_t add_val, bool is_zerocopy, void *stream);
int  gpu_stream_sync(void *stream);

#ifdef __cplusplus
}
#endif

#endif /* UVM_RUNTIME_H */

