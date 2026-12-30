#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/mm.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/atomic.h>
#include <linux/ktime.h>
#include <linux/version.h>

#include "uvm_sim_abi.h"

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Rupajiet Bhattacharjee");
MODULE_DESCRIPTION("Simulated UVM Page Fault & VMA Tracking Kernel Module");
MODULE_VERSION("1.0");

static dev_t dev_num;
static struct cdev uvmsim_cdev;
static struct class *uvmsim_class;

/* Atomic telemetry counters */
static atomic64_t stat_minor_faults = ATOMIC64_INIT(0);
static atomic64_t stat_major_faults = ATOMIC64_INIT(0);
static atomic64_t stat_mapped_pages = ATOMIC64_INIT(0);
static atomic64_t stat_last_pgoff   = ATOMIC64_INIT(0);
static atomic64_t stat_last_lat_ns  = ATOMIC64_INIT(0);

struct uvmsim_vma_priv {
    unsigned long num_pages;
    struct page **pages;
};

static void uvmsim_vma_open(struct vm_area_struct *vma)
{
    pr_info("uvmsim: VMA opened [0x%lx - 0x%lx]\n", vma->vm_start, vma->vm_end);
}

static void uvmsim_vma_close(struct vm_area_struct *vma)
{
    struct uvmsim_vma_priv *priv = vma->vm_private_data;
    unsigned long i;

    if (!priv)
        return;

    for (i = 0; i < priv->num_pages; i++) {
        if (priv->pages[i]) {
            __free_page(priv->pages[i]);
            atomic64_dec(&stat_mapped_pages);
        }
    }

    kvfree(priv->pages);
    kfree(priv);
    vma->vm_private_data = NULL;
    pr_info("uvmsim: VMA closed and backing pages freed\n");
}

/* Custom Page Fault Handler: Triggered on first touch of any 4KB virtual page */
static vm_fault_t uvmsim_vma_fault(struct vm_fault *vmf)
{
    struct vm_area_struct *vma = vmf->vma;
    struct uvmsim_vma_priv *priv = vma->vm_private_data;
    unsigned long pgoff = vmf->pgoff;
    struct page *page;
    u64 t_start, t_delta;

    t_start = ktime_get_ns();

    if (!priv || pgoff >= priv->num_pages)
        return VM_FAULT_SIGBUS;

    page = priv->pages[pgoff];
    if (!page) {
        page = alloc_page(GFP_KERNEL | __GFP_ZERO);
        if (!page)
            return VM_FAULT_OOM;

        /* Protect against concurrent faults on the same page */
        if (cmpxchg(&priv->pages[pgoff], NULL, page) != NULL) {
            __free_page(page);
            page = priv->pages[pgoff];
            atomic64_inc(&stat_minor_faults);
        } else {
            atomic64_inc(&stat_major_faults);
            atomic64_inc(&stat_mapped_pages);
        }
    } else {
        atomic64_inc(&stat_minor_faults);
    }

    get_page(page);
    vmf->page = page;

    t_delta = ktime_get_ns() - t_start;
    atomic64_set(&stat_last_pgoff, pgoff);
    atomic64_set(&stat_last_lat_ns, t_delta);

    return 0;
}

static const struct vm_operations_struct uvmsim_vm_ops = {
    .open  = uvmsim_vma_open,
    .close = uvmsim_vma_close,
    .fault = uvmsim_vma_fault,
};

static int uvmsim_mmap(struct file *filp, struct vm_area_struct *vma)
{
    unsigned long size = vma->vm_end - vma->vm_start;
    unsigned long num_pages = size >> PAGE_SHIFT;
    struct uvmsim_vma_priv *priv;

    if (num_pages == 0 || num_pages > UVM_MAX_PAGES)
        return -EINVAL;

    priv = kzalloc(sizeof(*priv), GFP_KERNEL);
    if (!priv)
        return -ENOMEM;

    priv->num_pages = num_pages;
    priv->pages = kvcalloc(num_pages, sizeof(struct page *), GFP_KERNEL);
    if (!priv->pages) {
        kfree(priv);
        return -ENOMEM;
    }

    vma->vm_ops = &uvmsim_vm_ops;
    vma->vm_private_data = priv;
    vm_flags_set(vma, VM_DONTEXPAND | VM_DONTDUMP);

    uvmsim_vma_open(vma);
    return 0;
}

static long uvmsim_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
    struct uvm_kmd_stats stats;

    switch (cmd) {
    case UVM_IOC_GET_STATS:
        stats.total_minor_faults    = atomic64_read(&stat_minor_faults);
        stats.total_major_faults    = atomic64_read(&stat_major_faults);
        stats.active_mapped_pages   = atomic64_read(&stat_mapped_pages);
        stats.last_fault_pgoff      = atomic64_read(&stat_last_pgoff);
        stats.last_fault_latency_ns = atomic64_read(&stat_last_lat_ns);

        if (copy_to_user((void __user *)arg, &stats, sizeof(stats)))
            return -EFAULT;
        return 0;

    case UVM_IOC_RESET_STATS:
        atomic64_set(&stat_minor_faults, 0);
        atomic64_set(&stat_major_faults, 0);
        atomic64_set(&stat_last_pgoff, 0);
        atomic64_set(&stat_last_lat_ns, 0);
        return 0;

    default:
        return -ENOTTY;
    }
}

static const struct file_operations uvmsim_fops = {
    .owner          = THIS_MODULE,
    .mmap           = uvmsim_mmap,
    .unlocked_ioctl = uvmsim_ioctl,
};

static int __init uvmsim_init(void)
{
    int ret;

    ret = alloc_chrdev_region(&dev_num, 0, 1, UVM_DEV_NAME);
    if (ret < 0)
        return ret;

    cdev_init(&uvmsim_cdev, &uvmsim_fops);
    ret = cdev_add(&uvmsim_cdev, dev_num, 1);
    if (ret < 0)
        goto err_chrdev;

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0)
    uvmsim_class = class_create(UVM_DEV_NAME);
#else
    uvmsim_class = class_create(THIS_MODULE, UVM_DEV_NAME);
#endif
    if (IS_ERR(uvmsim_class)) {
        ret = PTR_ERR(uvmsim_class);
        goto err_cdev;
    }

    if (IS_ERR(device_create(uvmsim_class, NULL, dev_num, NULL, UVM_DEV_NAME))) {
        ret = -ENOMEM;
        goto err_class;
    }

    pr_info("uvmsim: module loaded (/dev/%s)\n", UVM_DEV_NAME);
    return 0;

err_class:
    class_destroy(uvmsim_class);
err_cdev:
    cdev_del(&uvmsim_cdev);
err_chrdev:
    unregister_chrdev_region(dev_num, 1);
    return ret;
}

static void __exit uvmsim_exit(void)
{
    device_destroy(uvmsim_class, dev_num);
    class_destroy(uvmsim_class);
    cdev_del(&uvmsim_cdev);
    unregister_chrdev_region(dev_num, 1);
    pr_info("uvmsim: module unloaded\n");
}

module_init(uvmsim_init);
module_exit(uvmsim_exit);

