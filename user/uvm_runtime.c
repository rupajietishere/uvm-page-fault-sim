#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/ioctl.h>

#include "uvm_runtime.h"

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

int uvm_init(uvm_context_t *ctx, const uvm_config_t *cfg)
{
    memset(ctx, 0, sizeof(*ctx));
    ctx->cfg = *cfg;
    ctx->vma_bytes = (size_t)(cfg->total_pages * UVM_PAGE_SIZE);

    ctx->kmd_fd = open(UVM_DEV_PATH, O_RDWR);
    if (ctx->kmd_fd < 0) {
        perror("open /dev/uvmsim (did you run sudo insmod kmod/uvm_sim_kmd.ko?)");
        return -1;
    }

    ioctl(ctx->kmd_fd, UVM_IOC_RESET_STATS);

    ctx->vma_base = mmap(NULL, ctx->vma_bytes, PROT_READ | PROT_WRITE, MAP_SHARED, ctx->kmd_fd, 0);
    if (ctx->vma_base == MAP_FAILED) {
        perror("mmap /dev/uvmsim");
        close(ctx->kmd_fd);
        return -1;
    }

    ctx->page_table = calloc(cfg->total_pages, sizeof(uvm_pte_t));
    ctx->vram_slot_to_vpn = malloc(cfg->vram_quota_pages * sizeof(int64_t));
    if (!ctx->page_table || !ctx->vram_slot_to_vpn) {
        free(ctx->vram_slot_to_vpn);
        free(ctx->page_table);
        munmap(ctx->vma_base, ctx->vma_bytes);
        close(ctx->kmd_fd);
        return -1;
    }

    for (size_t i = 0; i < cfg->vram_quota_pages; i++) {
        ctx->vram_slot_to_vpn[i] = -1;
    }

    if (gpu_backend_init(&ctx->d_vram_pool, (size_t)(cfg->vram_quota_pages * UVM_PAGE_SIZE), &ctx->cuda_stream) != 0) {
        free(ctx->vram_slot_to_vpn);
        free(ctx->page_table);
        munmap(ctx->vma_base, ctx->vma_bytes);
        close(ctx->kmd_fd);
        return -1;
    }

    return 0;
}

void uvm_destroy(uvm_context_t *ctx)
{
    if (!ctx) return;

    gpu_stream_sync(ctx->cuda_stream);

    if (ctx->page_table) {
        for (size_t i = 0; i < ctx->cfg.total_pages; i++) {
            if (ctx->page_table[i].pinned_host_ptr) {
                gpu_free_pinned_page(ctx->page_table[i].pinned_host_ptr);
            }
        }
        free(ctx->page_table);
    }

    free(ctx->vram_slot_to_vpn);
    gpu_backend_destroy(ctx->d_vram_pool, ctx->cuda_stream);

    if (ctx->vma_base && ctx->vma_base != MAP_FAILED) {
        munmap(ctx->vma_base, ctx->vma_bytes);
    }
    if (ctx->kmd_fd >= 0) {
        close(ctx->kmd_fd);
    }
}

static size_t uvm_evict_vram_slot(uvm_context_t *ctx)
{
    while (1) {
        size_t slot = ctx->clock_hand;
        int64_t victim_vpn = ctx->vram_slot_to_vpn[slot];
        ctx->clock_hand = (ctx->clock_hand + 1) % ctx->cfg.vram_quota_pages;

        if (victim_vpn < 0) {
            return slot;
        }

        uvm_pte_t *victim = &ctx->page_table[victim_vpn];
        if (victim->ref_bit) {
            victim->ref_bit = 0;
            continue;
        }

        if (victim->dirty_bit) {
            uint8_t *host_dst = ctx->vma_base + ((size_t)victim_vpn * UVM_PAGE_SIZE);
            uint8_t *gpu_src  = ctx->d_vram_pool + (slot * UVM_PAGE_SIZE);
            gpu_migrate_d2h_async(host_dst, gpu_src, UVM_PAGE_SIZE, ctx->cuda_stream);
            gpu_stream_sync(ctx->cuda_stream);
            ctx->metrics.pages_evicted_d2h++;
        }

        victim->state = UVM_PAGE_HOST_RESIDENT;
        victim->dirty_bit = 0;
        ctx->vram_slot_to_vpn[slot] = -1;
        ctx->vram_used_slots--;
        return slot;
    }
}

static int uvm_promote_to_zerocopy(uvm_context_t *ctx, size_t vpn)
{
    uvm_pte_t *pte = &ctx->page_table[vpn];
    if (pte->state == UVM_PAGE_PINNED_ZERO_COPY)
        return 0;

    void *pinned = NULL;
    if (gpu_alloc_pinned_page(&pinned, UVM_PAGE_SIZE) != 0)
        return -1;

    uint8_t *host_src = ctx->vma_base + (vpn * UVM_PAGE_SIZE);
    if (pte->state == UVM_PAGE_GPU_RESIDENT) {
        uint8_t *gpu_src = ctx->d_vram_pool + (pte->gpu_slot * UVM_PAGE_SIZE);
        gpu_migrate_d2h_async((uint8_t *)pinned, gpu_src, UVM_PAGE_SIZE, ctx->cuda_stream);
        gpu_stream_sync(ctx->cuda_stream);
        ctx->vram_slot_to_vpn[pte->gpu_slot] = -1;
        ctx->vram_used_slots--;
    } else {
        memcpy(pinned, host_src, UVM_PAGE_SIZE);
    }

    pte->pinned_host_ptr = pinned;
    pte->state = UVM_PAGE_PINNED_ZERO_COPY;
    ctx->metrics.pages_pinned_zerocopy++;
    return 0;
}

static int uvm_fault_in_gpu_page(uvm_context_t *ctx, size_t vpn)
{
    uvm_pte_t *pte = &ctx->page_table[vpn];

    if (pte->state == UVM_PAGE_PINNED_ZERO_COPY) {
        return 0;
    }

    if (pte->state == UVM_PAGE_GPU_RESIDENT) {
        pte->ref_bit = 1;
        return 0;
    }

    double t0 = now_ms();
    ctx->metrics.gpu_page_faults++;
    pte->ping_pong_count++;

    if (ctx->cfg.enable_thrash_pinning && pte->ping_pong_count >= ctx->cfg.thrash_threshold) {
        int rc = uvm_promote_to_zerocopy(ctx, vpn);
        ctx->metrics.migration_stall_ms += (now_ms() - t0);
        return rc;
    }

    size_t target_slot = 0;
    if (ctx->vram_used_slots < ctx->cfg.vram_quota_pages) {
        for (size_t i = 0; i < ctx->cfg.vram_quota_pages; i++) {
            if (ctx->vram_slot_to_vpn[i] == -1) {
                target_slot = i;
                break;
            }
        }
    } else {
        target_slot = uvm_evict_vram_slot(ctx);
    }

    uint8_t *host_src = ctx->vma_base + (vpn * UVM_PAGE_SIZE);
    uint8_t *gpu_dst  = ctx->d_vram_pool + (target_slot * UVM_PAGE_SIZE);

    gpu_migrate_h2d_async(gpu_dst, host_src, UVM_PAGE_SIZE, ctx->cuda_stream);
    gpu_stream_sync(ctx->cuda_stream);

    pte->state = UVM_PAGE_GPU_RESIDENT;
    pte->gpu_slot = target_slot;
    pte->ref_bit = 1;
    ctx->vram_slot_to_vpn[target_slot] = (int64_t)vpn;
    ctx->vram_used_slots++;
    ctx->metrics.pages_migrated_h2d++;
    ctx->metrics.migration_stall_ms += (now_ms() - t0);

    return 0;
}

int uvm_gpu_access_range(uvm_context_t *ctx, size_t start_page, size_t num_pages, uint8_t add_val)
{
    double t_start = now_ms();

    for (size_t i = 0; i < num_pages; i++) {
        size_t vpn = start_page + i;
        if (vpn >= ctx->cfg.total_pages) break;

        uvm_pte_t *pte = &ctx->page_table[vpn];
        if (pte->state != UVM_PAGE_GPU_RESIDENT && pte->state != UVM_PAGE_PINNED_ZERO_COPY) {
            size_t batch = ctx->cfg.prefetch_batch_pages > 0 ? ctx->cfg.prefetch_batch_pages : 1;
            for (size_t p = 0; p < batch && (vpn + p) < ctx->cfg.total_pages; p++) {
                if (uvm_fault_in_gpu_page(ctx, vpn + p) != 0)
                    return -1;
            }
        }

        if (pte->state == UVM_PAGE_PINNED_ZERO_COPY) {
            gpu_launch_compute_kernel((uint8_t *)pte->pinned_host_ptr, UVM_PAGE_SIZE, add_val, true, ctx->cuda_stream);
        } else {
            uint8_t *gpu_ptr = ctx->d_vram_pool + (pte->gpu_slot * UVM_PAGE_SIZE);
            pte->ref_bit = 1;
            pte->dirty_bit = 1;
            gpu_launch_compute_kernel(gpu_ptr, UVM_PAGE_SIZE, add_val, false, ctx->cuda_stream);
        }
    }

    gpu_stream_sync(ctx->cuda_stream);
    ctx->metrics.total_exec_ms += (now_ms() - t_start);
    return 0;
}

int uvm_cpu_access_page(uvm_context_t *ctx, size_t vpn, uint8_t xor_val)
{
    if (vpn >= ctx->cfg.total_pages) return -1;
    double t_start = now_ms();

    uvm_pte_t *pte = &ctx->page_table[vpn];

    if (pte->state == UVM_PAGE_PINNED_ZERO_COPY) {
        uint8_t *ptr = (uint8_t *)pte->pinned_host_ptr;
        ptr[0] ^= xor_val;
        ctx->metrics.total_exec_ms += (now_ms() - t_start);
        return 0;
    }

    if (pte->state == UVM_PAGE_GPU_RESIDENT) {
        double t0 = now_ms();
        ctx->metrics.cpu_page_faults++;
        pte->ping_pong_count++;

        if (ctx->cfg.enable_thrash_pinning && pte->ping_pong_count >= ctx->cfg.thrash_threshold) {
            uvm_promote_to_zerocopy(ctx, vpn);
            uint8_t *ptr = (uint8_t *)pte->pinned_host_ptr;
            ptr[0] ^= xor_val;
            ctx->metrics.migration_stall_ms += (now_ms() - t0);
            ctx->metrics.total_exec_ms += (now_ms() - t_start);
            return 0;
        }

        uint8_t *host_dst = ctx->vma_base + (vpn * UVM_PAGE_SIZE);
        uint8_t *gpu_src  = ctx->d_vram_pool + (pte->gpu_slot * UVM_PAGE_SIZE);
        gpu_migrate_d2h_async(host_dst, gpu_src, UVM_PAGE_SIZE, ctx->cuda_stream);
        gpu_stream_sync(ctx->cuda_stream);

        ctx->vram_slot_to_vpn[pte->gpu_slot] = -1;
        ctx->vram_used_slots--;
        pte->state = UVM_PAGE_HOST_RESIDENT;
        pte->dirty_bit = 0;
        ctx->metrics.pages_evicted_d2h++;
        ctx->metrics.migration_stall_ms += (now_ms() - t0);
    }

    uint8_t *host_ptr = ctx->vma_base + (vpn * UVM_PAGE_SIZE);
    host_ptr[0] ^= xor_val;
    pte->state = UVM_PAGE_HOST_RESIDENT;
    ctx->metrics.total_exec_ms += (now_ms() - t_start);
    return 0;
}

void uvm_print_report(const char *label, const uvm_context_t *ctx)
{
    struct uvm_kmd_stats kstats;
    memset(&kstats, 0, sizeof(kstats));
    ioctl(ctx->kmd_fd, UVM_IOC_GET_STATS, &kstats);

    printf("\n============================================================\n");
    printf(" BENCHMARK: %s\n", label);
    printf("============================================================\n");
    printf(" Dataset / VRAM Quota    : %zu MB / %zu MB\n",
           (size_t)((ctx->cfg.total_pages * UVM_PAGE_SIZE) / (1024 * 1024)),
           (size_t)((ctx->cfg.vram_quota_pages * UVM_PAGE_SIZE) / (1024 * 1024)));
    printf(" Prefetch Batch Size     : %zu pages (%zu KB)\n",
           ctx->cfg.prefetch_batch_pages, (ctx->cfg.prefetch_batch_pages * 4));
    printf(" Thrashing Mitigation    : %s (threshold=%u)\n",
           ctx->cfg.enable_thrash_pinning ? "ENABLED" : "DISABLED", ctx->cfg.thrash_threshold);
    printf("------------------------------------------------------------\n");
    printf(" Kernel VMA Major Faults : %lu (last latency: %lu ns)\n",
    (unsigned long)kstats.total_major_faults, (unsigned long)kstats.last_fault_latency_ns);
    printf(" GPU Page Faults         : %lu\n", (unsigned long)ctx->metrics.gpu_page_faults);
    printf(" CPU Page Faults         : %lu\n", (unsigned long)ctx->metrics.cpu_page_faults);
    printf(" Pages Migrated (H2D)    : %lu\n", (unsigned long)ctx->metrics.pages_migrated_h2d);
    printf(" Pages Evicted  (D2H)    : %lu\n", (unsigned long)ctx->metrics.pages_evicted_d2h);
    printf(" Zero-Copy Pinned Pages  : %lu\n", (unsigned long)ctx->metrics.pages_pinned_zerocopy);
    printf(" Migration Stall Time    : %.2f ms\n", ctx->metrics.migration_stall_ms);
    printf(" Total Workload Time     : %.2f ms\n", ctx->metrics.total_exec_ms);
    printf("============================================================\n");
}
