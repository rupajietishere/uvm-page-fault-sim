#include <cuda_runtime.h>
#include <stdio.h>
#include "uvm_runtime.h"

#define CUDA_CHECK(call) do {                                           \
    cudaError_t err = (call);                                           \
    if (err != cudaSuccess) {                                           \
        fprintf(stderr, "CUDA Error at %s:%d -> %s\n",                  \
                __FILE__, __LINE__, cudaGetErrorString(err));           \
        return -1;                                                      \
    }                                                                   \
} while (0)

/* Real GPU compute kernel operating on migrated VRAM or Zero-Copy PCIe pages */
__global__ void uvm_transform_kernel(uint8_t *data, size_t bytes, uint8_t add_val)
{
    size_t idx = (size_t)blockIdx.x * blockDim.x + threadIdx.x;
    if (idx < bytes) {
        data[idx] = (uint8_t)(data[idx] + add_val);
    }
}

extern "C" int gpu_backend_init(uint8_t **d_vram_pool, size_t vram_bytes, void **stream_out)
{
    cudaStream_t stream;
    CUDA_CHECK(cudaSetDeviceFlags(cudaDeviceMapHost));
    CUDA_CHECK(cudaMalloc((void **)d_vram_pool, vram_bytes));
    CUDA_CHECK(cudaStreamCreate(&stream));
    *stream_out = (void *)stream;
    return 0;
}

extern "C" void gpu_backend_destroy(uint8_t *d_vram_pool, void *stream)
{
    if (stream) {
        cudaStreamDestroy((cudaStream_t)stream);
    }
    if (d_vram_pool) {
        cudaFree(d_vram_pool);
    }
}

extern "C" int gpu_alloc_pinned_page(void **host_ptr, size_t bytes)
{
    CUDA_CHECK(cudaHostAlloc(host_ptr, bytes, cudaHostAllocMapped));
    return 0;
}

extern "C" void gpu_free_pinned_page(void *host_ptr)
{
    if (host_ptr) {
        cudaFreeHost(host_ptr);
    }
}

extern "C" int gpu_migrate_h2d_async(uint8_t *dst_gpu, const uint8_t *src_host, size_t bytes, void *stream)
{
    CUDA_CHECK(cudaMemcpyAsync(dst_gpu, src_host, bytes, cudaMemcpyHostToDevice, (cudaStream_t)stream));
    return 0;
}

extern "C" int gpu_migrate_d2h_async(uint8_t *dst_host, const uint8_t *src_gpu, size_t bytes, void *stream)
{
    CUDA_CHECK(cudaMemcpyAsync(dst_host, src_gpu, bytes, cudaMemcpyDeviceToHost, (cudaStream_t)stream));
    return 0;
}

extern "C" int gpu_launch_compute_kernel(uint8_t *d_page_ptr, size_t bytes, uint8_t add_val, bool is_zerocopy, void *stream)
{
    uint8_t *target_ptr = d_page_ptr;
    if (is_zerocopy) {
        CUDA_CHECK(cudaHostGetDevicePointer((void **)&target_ptr, (void *)d_page_ptr, 0));
    }

    int threads = 256;
    int blocks = (int)((bytes + threads - 1) / threads);
    uvm_transform_kernel<<<blocks, threads, 0, (cudaStream_t)stream>>>(target_ptr, bytes, add_val);
    CUDA_CHECK(cudaGetLastError());
    return 0;
}

extern "C" int gpu_stream_sync(void *stream)
{
    CUDA_CHECK(cudaStreamSynchronize((cudaStream_t)stream));
    return 0;
}

