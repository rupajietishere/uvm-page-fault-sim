#include <stdio.h>
#include <stdlib.h>
#include "uvm_runtime.h"

static void run_oversubscribed_scan(size_t prefetch_pages, const char *title)
{
    uvm_config_t cfg = {
        .total_pages           = 8192,  /* 32 MB virtual dataset */
        .vram_quota_pages      = 2048,  /*  8 MB artificial VRAM quota (4x oversubscription) */
        .prefetch_batch_pages  = prefetch_pages,
        .thrash_threshold      = 4,
        .enable_thrash_pinning = true
    };

    uvm_context_t ctx;
    if (uvm_init(&ctx, &cfg) != 0) {
        fprintf(stderr, "Failed to initialize UVM runtime.\n");
        exit(1);
    }

    /* Stream through all 32 MB on the GPU, forcing Clock eviction */
    uvm_gpu_access_range(&ctx, 0, cfg.total_pages, 1);

    uvm_print_report(title, &ctx);
    uvm_destroy(&ctx);
}

static void run_thrashing_workload(bool enable_pinning, const char *title)
{
    uvm_config_t cfg = {
        .total_pages           = 1024,  /* 4 MB working set */
        .vram_quota_pages      = 512,   /* 2 MB VRAM quota */
        .prefetch_batch_pages  = 1,
        .thrash_threshold      = 3,
        .enable_thrash_pinning = enable_pinning
    };

    uvm_context_t ctx;
    if (uvm_init(&ctx, &cfg) != 0) {
        fprintf(stderr, "Failed to initialize UVM runtime.\n");
        exit(1);
    }

    /* Simulate 16 pages ping-ponging 10 times between CPU and GPU */
    for (int iter = 0; iter < 10; iter++) {
        uvm_gpu_access_range(&ctx, 0, 16, 1);
        for (size_t p = 0; p < 16; p++) {
            uvm_cpu_access_page(&ctx, p, 0x5A);
        }
    }

    uvm_print_report(title, &ctx);
    uvm_destroy(&ctx);
}

int main(void)
{
    printf("Starting UVM Page Fault & Migration Simulator on NVIDIA GPU...\n");

    run_oversubscribed_scan(1,  "1. Oversubscribed VRAM (32MB/8MB) - 4KB Demand Paging");
    run_oversubscribed_scan(16, "2. Oversubscribed VRAM (32MB/8MB) - 64KB Spatial Prefetching");
    run_thrashing_workload(false, "3A. CPU<->GPU Thrashing Contention - Pinning OFF");
    run_thrashing_workload(true,  "3B. CPU<->GPU Thrashing Contention - Zero-Copy Pinning ON");

    return 0;
}

