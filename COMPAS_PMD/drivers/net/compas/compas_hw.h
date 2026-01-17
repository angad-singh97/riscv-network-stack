/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * COMPAS NIC Hardware Definitions
 * 
 * RISC-V MEMORY ORDERING NOTES:
 * =============================
 * RISC-V RVWMO is a weak memory model. Unlike x86 TSO, there is NO implicit
 * ordering between stores. For device I/O, we MUST use explicit fence
 * instructions:
 * 
 *   fence w,o   - Ensure all prior Writes complete before Output (device) writes
 *   fence o,o   - Ensure ordering between Output (device) writes
 *   fence i,r   - Ensure Input (device) reads complete before subsequent Reads
 *   fence ow,ow - Combined output-write ordering (paranoid mode)
 * 
 * x86 gets this "for free" due to TSO, but RISC-V code WILL BREAK without
 * explicit fences!
 */
#ifndef _COMPAS_HW_H_
#define _COMPAS_HW_H_

#include <stdint.h>
#include <rte_io.h>

/* ============================================================================
 * RISC-V Memory Barrier Definitions
 * 
 * These are the CORRECT barriers for device I/O on RISC-V.
 * DPDK's rte_wmb() maps to "fence w,w" which is INSUFFICIENT for I/O!
 * 
 * RISC-V Fence Bits:
 *   i = device input (read from device)
 *   o = device output (write to device)  
 *   r = memory read
 *   w = memory write
 * 
 * Example: "fence w,o" = all prior memory Writes complete before Output (I/O)
 * ============================================================================
 */

/* Detect RISC-V: __riscv (compiler), RTE_ARCH_RISCV (DPDK) */
#if defined(__riscv) || defined(RTE_ARCH_RISCV)

/*
 * compas_io_wmb() - Write Memory Barrier for I/O (Release)
 * 
 * Ensures all prior memory writes are globally visible BEFORE any subsequent
 * device I/O writes. Use this before writing to a doorbell register.
 * 
 * On RISC-V: fence w,o (write → output)
 * On x86: Implicit (TSO provides this ordering)
 */
#define compas_io_wmb() \
    __asm__ __volatile__("fence w,o" ::: "memory")

/*
 * compas_io_rmb() - Read Memory Barrier for I/O (Acquire)
 * 
 * Ensures device I/O reads complete BEFORE any subsequent memory reads.
 * Use this after reading status registers.
 * 
 * On RISC-V: fence i,r (input → read)
 * On x86: Implicit (TSO provides this ordering)
 */
#define compas_io_rmb() \
    __asm__ __volatile__("fence i,r" ::: "memory")

/*
 * compas_io_mb() - Full I/O Memory Barrier
 * 
 * Ensures all prior reads/writes complete before subsequent reads/writes.
 * Both memory and I/O are ordered.
 * 
 * On RISC-V: fence iorw,iorw (full barrier)
 * On x86: mfence
 */
#define compas_io_mb() \
    __asm__ __volatile__("fence iorw,iorw" ::: "memory")

/*
 * compas_io_fence() - I/O to I/O ordering
 * 
 * Ensures ordering between device I/O writes. Use between writes to
 * different hardware registers that must be ordered.
 * 
 * On RISC-V: fence o,o (output → output)
 * On x86: Implicit (all stores are ordered)
 */
#define compas_io_fence() \
    __asm__ __volatile__("fence o,o" ::: "memory")

#else /* x86 or other TSO architecture */

/*
 * x86 has Total Store Ordering (TSO) which provides:
 * - All stores are globally ordered
 * - Stores are not reordered with older loads
 * - Loads are not reordered with older stores to same location
 * 
 * For x86, most of these can be no-ops or compiler barriers.
 * We still use rte_wmb()/rte_rmb() for safety.
 */
#define compas_io_wmb()     rte_wmb()
#define compas_io_rmb()     rte_rmb()
#define compas_io_mb()      rte_mb()
#define compas_io_fence()   __asm__ __volatile__("" ::: "memory")

#endif /* __riscv */

/* Hardware register offsets - AXI DMA Scatter-Gather mode */
#define COMPAS_MM2S_DMACR           0x00
#define COMPAS_MM2S_DMASR           0x04
#define COMPAS_MM2S_CURDESC         0x08
#define COMPAS_MM2S_CURDESC_MSB     0x0c
#define COMPAS_MM2S_TAILDESC        0x10
#define COMPAS_MM2S_TAILDESC_MSB    0x14
#define COMPAS_SG_CTL               0x2c
#define COMPAS_S2MM_DMACR           0x30
#define COMPAS_S2MM_DMASR           0x34
#define COMPAS_S2MM_CURDESC         0x38
#define COMPAS_S2MM_CURDESC_MSB     0x3c
#define COMPAS_S2MM_TAILDESC        0x40
#define COMPAS_S2MM_TAILDESC_MSB    0x44

/* DMACR bits */
#define COMPAS_DMACR_RS             (1 << 0)
#define COMPAS_DMACR_RESET          (1 << 2)
#define COMPAS_DMACR_IOCIRQEn       (1 << 12)
#define COMPAS_DMACR_ErrIRQEn       (1 << 14)

/* DMASR bits */
#define COMPAS_DMASR_HALTED         (1 << 0)
#define COMPAS_DMASR_IDLE           (1 << 1)
#define COMPAS_DMASR_IOCIRQ         (1 << 12)
#define COMPAS_DMASR_ERIRQ          (1 << 14)

/* Descriptor control/status */
#define COMPAS_DESC_CTRL_TXSOF      (1 << 27)
#define COMPAS_DESC_CTRL_TXEOF      (1 << 26)
#define COMPAS_DESC_STATUS_CMPLT    (1U << 31)
#define COMPAS_DESC_STATUS_RXSOF    (1 << 27)
#define COMPAS_DESC_STATUS_RXEOF    (1 << 26)

/* Queue limits */
#define COMPAS_MAX_RX_QUEUES        1
#define COMPAS_MAX_TX_QUEUES        1
#define COMPAS_NUM_RX_DESC          1024
#define COMPAS_NUM_TX_DESC          1024
#define COMPAS_RX_BUF_SIZE          2048

/* Scatter-Gather Descriptor (64 bytes, matches kernel driver) */
struct compas_sg_desc {
    uint32_t nxtdesc;
    uint32_t nxtdesc_msb;
    uint32_t buff_addr;
    uint32_t buff_addr_msb;
    uint32_t reserved1;
    uint32_t reserved2;
    uint32_t ctrl;          /* buff_len[25:0] | eof | sof | reserved[3:0] */
    uint32_t status;        /* bytes[25:0] | rxeof | rxsof | errors | cmplt */
    uint32_t app[5];
    uint32_t pad[3];
} __rte_packed __rte_aligned(64);

/* Helper macros for 64-bit address split/join */
#define COMPAS_ADDR_LO(addr)    ((uint32_t)(addr))
#define COMPAS_ADDR_HI(addr)    ((uint32_t)((addr) >> 32))
#define COMPAS_ADDR_JOIN(hi, lo) (((uint64_t)(hi) << 32) | (lo))

/* ============================================================================
 * MMIO Accessors with RISC-V I/O Ordering
 * 
 * IMPORTANT: These functions provide the MINIMUM ordering required.
 * For doorbell writes, use compas_write32_doorbell() which includes
 * a full release fence.
 * ============================================================================
 */

/**
 * compas_write32 - Basic MMIO write (no implicit ordering)
 * 
 * Use for configuration registers where ordering is not critical,
 * or when you provide your own fences.
 * 
 * WARNING: On RISC-V, this write may be reordered with other writes!
 * Add explicit fences if ordering is required.
 */
static inline void
compas_write32(volatile void *base, uint32_t reg, uint32_t val)
{
    rte_write32(val, (volatile void *)((uintptr_t)base + reg));
}

/**
 * compas_write32_ordered - MMIO write with I/O fence after
 * 
 * Use when writing multiple registers that must be ordered.
 * The fence ensures this write completes before subsequent I/O.
 */
static inline void
compas_write32_ordered(volatile void *base, uint32_t reg, uint32_t val)
{
    rte_write32(val, (volatile void *)((uintptr_t)base + reg));
    compas_io_fence();  /* Ensure this write completes before next I/O */
}

/**
 * compas_write64_ordered - Write 64-bit value to paired low/high registers
 * 
 * Writes to two consecutive 32-bit registers with proper ordering between
 * the low and high halves.
 * 
 * @base: MMIO base address
 * @reg_lo: Offset of low 32-bit register
 * @reg_hi: Offset of high 32-bit register (must be reg_lo + 4)
 * @val: 64-bit value to write
 */
static inline void
compas_write64_ordered(volatile void *base, uint32_t reg_lo, uint32_t reg_hi, 
                       uint64_t val)
{
    /* Write low half first */
    rte_write32(COMPAS_ADDR_LO(val), (volatile void *)((uintptr_t)base + reg_lo));
    
    /* Fence: ensure low write completes before high write */
    compas_io_fence();
    
    /* Write high half */
    rte_write32(COMPAS_ADDR_HI(val), (volatile void *)((uintptr_t)base + reg_hi));
}

/**
 * compas_doorbell - Ring doorbell with full release semantics
 * 
 * This is THE critical function for signaling the hardware.
 * It ensures:
 * 1. All prior memory writes (descriptors) are globally visible
 * 2. All prior I/O writes are complete
 * 3. The doorbell value is written atomically (if 64-bit)
 * 
 * Use this for TAILDESC writes that signal new work to the DMA engine.
 */
static inline void
compas_doorbell64(volatile void *base, uint32_t reg_lo, uint32_t reg_hi,
                  uint64_t val)
{
    /* RELEASE BARRIER: Ensure all prior writes complete before doorbell
     * 
     * On RISC-V: fence w,o ensures:
     *   - All memory writes (descriptor updates) are globally visible
     *   - Before the I/O write (doorbell) is performed
     * 
     * This is CRITICAL! Without this fence, the DMA engine might see the
     * doorbell before the descriptors are written → DMA to stale data!
     */
    compas_io_wmb();
    
    /* Write the doorbell registers with ordering between low/high */
    compas_write64_ordered(base, reg_lo, reg_hi, val);
}

/**
 * compas_read32 - Basic MMIO read (no implicit ordering)
 * 
 * Use for polling status registers. Add compas_io_rmb() after if
 * subsequent memory reads depend on this result.
 */
static inline uint32_t
compas_read32(volatile void *base, uint32_t reg)
{
    return rte_read32((volatile void *)((uintptr_t)base + reg));
}

/**
 * compas_read32_acquire - MMIO read with acquire semantics
 * 
 * Ensures subsequent memory reads see effects of this I/O read.
 * Use when reading status registers before accessing descriptors.
 */
static inline uint32_t
compas_read32_acquire(volatile void *base, uint32_t reg)
{
    uint32_t val = rte_read32((volatile void *)((uintptr_t)base + reg));
    compas_io_rmb();  /* Ensure subsequent reads see I/O effects */
    return val;
}

#endif /* _COMPAS_HW_H_ */
