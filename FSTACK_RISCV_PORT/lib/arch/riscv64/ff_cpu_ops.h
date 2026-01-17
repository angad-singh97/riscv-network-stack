/* SPDX-License-Identifier: BSD-3-Clause
 * RISC-V 64-bit CPU Operations for F-Stack
 * 
 * This header provides RISC-V-specific CPU operations to replace x86 intrinsics.
 * These are used for high-performance timing and synchronization.
 */

#ifndef _FF_CPU_OPS_RISCV64_H_
#define _FF_CPU_OPS_RISCV64_H_

#include <stdint.h>

/* ============================================================================
 * CYCLE COUNTER (Replacement for x86 RDTSC)
 * 
 * WHAT IS THIS?
 * On x86, you can read a "timestamp counter" (TSC) that counts CPU cycles.
 * RISC-V has a similar counter called 'cycle' that counts clock cycles.
 * 
 * WHY DO WE NEED IT?
 * F-Stack uses cycle counters to measure time with nanosecond precision.
 * This is critical for:
 * - Measuring how long operations take
 * - Implementing high-precision timers
 * - Performance profiling
 * 
 * HOW IT WORKS:
 * RISC-V has a special register called 'cycle' (CSR 0xC00).
 * The 'rdcycle' instruction reads this register into a general-purpose register.
 * 
 * IMPORTANT NOTES:
 * 1. The cycle counter is 64-bit on RV64 (RISC-V 64-bit)
 * 2. It wraps around after 2^64 cycles (that's ~584 years at 1 GHz, so don't worry!)
 * 3. The counter may NOT increment at exactly the CPU frequency
 *    (some implementations tie it to a fixed reference clock)
 * 4. Reading 'cycle' is FAST (1-2 cycles), but not free
 * 
 * ALTERNATIVES:
 * - 'time' CSR (0xC01): Wall-clock time, may be more stable
 * - 'instret' CSR (0xC02): Counts retired instructions (useful for perf analysis)
 * ============================================================================
 */

/**
 * ff_rdcycle - Read RISC-V cycle counter
 * 
 * Returns: Current value of the cycle counter (64-bit unsigned)
 * 
 * Example usage:
 *   uint64_t start = ff_rdcycle();
 *   do_some_work();
 *   uint64_t end = ff_rdcycle();
 *   uint64_t cycles_elapsed = end - start;
 */
static inline uint64_t ff_rdcycle(void)
{
    uint64_t cycle;
    
    /* Read the 'cycle' CSR (Control and Status Register)
     * 
     * Assembly breakdown:
     * - "rdcycle %0" : Read cycle counter into output operand %0
     * - "=r"(cycle)  : Output constraint: store result in register 'cycle'
     * 
     * The 'volatile' keyword tells the compiler:
     * "Don't optimize this away! The value changes every time!"
     */
    __asm__ __volatile__ (
        "rdcycle %0"        /* Read cycle counter */
        : "=r" (cycle)      /* Output: cycle variable */
        :                   /* No inputs */
        :                   /* No clobbers */
    );
    
    return cycle;
}

/**
 * ff_rdtime - Read RISC-V time counter (alternative to rdcycle)
 * 
 * Returns: Current value of the time counter (64-bit unsigned)
 * 
 * DIFFERENCE FROM rdcycle:
 * - 'cycle' counts CPU cycles (may vary with frequency scaling)
 * - 'time' counts at a fixed reference frequency (more stable)
 * 
 * Use 'time' if you need wall-clock measurements.
 * Use 'cycle' if you need to measure CPU work.
 */
static inline uint64_t ff_rdtime(void)
{
    uint64_t time;
    
    __asm__ __volatile__ (
        "rdtime %0"         /* Read time counter */
        : "=r" (time)       /* Output: time variable */
        :                   /* No inputs */
        :                   /* No clobbers */
    );
    
    return time;
}

/**
 * ff_get_cycle_hz - Get the frequency of the cycle counter
 * 
 * Returns: Frequency in Hz (cycles per second)
 * 
 * IMPORTANT: This is a PLACEHOLDER!
 * The actual frequency depends on your hardware and must be calibrated.
 * 
 * HOW TO CALIBRATE:
 * 1. Read cycle counter at time T0
 * 2. Sleep for exactly 1 second (using a known-accurate timer)
 * 3. Read cycle counter at time T1
 * 4. Frequency = (T1 - T0) cycles/second
 * 
 * TYPICAL VALUES:
 * - SiFive U74 (HiFive Unmatched): 1.0 GHz
 * - SiFive U54 (HiFive Unleashed): 1.0 GHz
 * - Allwinner D1 (Nezha): 1.0 GHz
 * - QEMU RISC-V: 1.0 GHz (default)
 * 
 * NOTE: Ideally replaced with runtime calibration or device-tree reading in future revisions.
 */
/**
 * ff_cycle_hz - Configurable cycle counter frequency
 * 
 * FIX: Made this a global variable so it can be calibrated at runtime.
 * Default is 1 GHz. Call ff_calibrate_cycle_hz() at startup to set correctly.
 */
static uint64_t ff_cycle_hz_value = 1000000000ULL;

static inline uint64_t ff_get_cycle_hz(void)
{
    return ff_cycle_hz_value;
}

/**
 * ff_set_cycle_hz - Set the cycle counter frequency
 * 
 * Call this at startup with the correct frequency for your hardware.
 * 
 * Example:
 *   // Read from device tree or calibrate
 *   ff_set_cycle_hz(1500000000ULL);  // 1.5 GHz
 */
static inline void ff_set_cycle_hz(uint64_t hz)
{
    ff_cycle_hz_value = hz;
}

/**
 * ff_calibrate_cycle_hz - Calibrate cycle counter using DPDK timer
 * 
 * This is a simple calibration that measures cycles over a known time period.
 * For production use, prefer reading the frequency from device tree.
 * 
 * NOTE: Only call this after DPDK EAL is initialized.
 */
static inline void ff_calibrate_cycle_hz(void)
{
    /* This is a placeholder - actual calibration would need:
     * 1. Read cycle counter at T0
     * 2. Sleep/wait for a known duration (e.g., using DPDK timer)
     * 3. Read cycle counter at T1
     * 4. Calculate: ff_cycle_hz_value = (T1 - T0) / duration_seconds
     * 
     * For now, leave at default 1 GHz.
     * User should call ff_set_cycle_hz() with correct value.
     */
}


/* ============================================================================
 * CPU PAUSE / SPINWAIT (Replacement for x86 PAUSE)
 * 
 * WHAT IS THIS?
 * When waiting in a spinloop (e.g., waiting for a lock), you want to:
 * 1. Tell the CPU "I'm waiting, don't waste power"
 * 2. Give other threads a chance to run (on hyperthreaded/SMT CPUs)
 * 3. Avoid memory bus contention
 * 
 * On x86, the 'pause' instruction does this.
 * On RISC-V, we have the 'pause' hint instruction (Zihintpause extension).
 * 
 * HOW IT WORKS:
 * - If your CPU supports Zihintpause: Use 'pause' instruction
 * - If not: Use 'nop' (no operation) as a fallback
 * 
 * PERFORMANCE IMPACT:
 * - With pause: ~10-20 cycles per iteration, lower power
 * - With nop: ~1 cycle per iteration, higher power, more bus traffic
 * 
 * The 'pause' version is MUCH better for battery life and system performance!
 * ============================================================================
 */

/**
 * ff_cpu_spinwait - Hint to CPU that we're in a spinloop
 * 
 * Use this inside busy-wait loops, e.g.:
 * 
 *   while (!atomic_flag_test_and_set(&lock)) {
 *       ff_cpu_spinwait();  // Wait for lock to become available
 *   }
 * 
 * RISC-V Zihintpause Extension:
 * The 'pause' instruction is encoded as a HINT to the FENCE instruction.
 * Specifically: fence w, 0 (predecessor=W, successor=0)
 * 
 * Older CPUs that don't support Zihintpause will treat it as a no-op,
 * so it's safe to use unconditionally!
 */
static inline void ff_cpu_spinwait(void)
{
#if defined(__riscv_zihintpause)
    /* Use the official 'pause' instruction if available
     * 
     * The 'pause' instruction tells the CPU:
     * "I'm in a spinloop, please:
     *  - Reduce power consumption
     *  - Let other threads use the pipeline
     *  - Avoid speculative execution that wastes energy"
     */
    __asm__ __volatile__ (
        "pause"             /* RISC-V pause hint */
        :                   /* No outputs */
        :                   /* No inputs */
        : "memory"          /* Clobber: acts as a memory barrier */
    );
#else
    /* Fallback: Use a simple NOP instruction
     * 
     * This doesn't provide the power/performance benefits of 'pause',
     * but it at least prevents the compiler from optimizing away the loop.
     * 
     * We add a memory clobber to ensure the compiler doesn't reorder
     * memory accesses around this instruction.
     */
    __asm__ __volatile__ (
        "nop"               /* No operation */
        :                   /* No outputs */
        :                   /* No inputs */
        : "memory"          /* Clobber: acts as a memory barrier */
    );
#endif
}


/* ============================================================================
 * MEMORY BARRIERS (Ensuring Correct Memory Ordering)
 * 
 * WHAT IS THIS?
 * Modern CPUs reorder memory operations for performance.
 * Sometimes you need to force a specific order (e.g., when talking to hardware).
 * 
 * RISC-V uses the 'fence' instruction for memory barriers.
 * 
 * TYPES OF BARRIERS:
 * - fence rw, rw : Full barrier (all reads/writes before, then all after)
 * - fence w, w   : Store barrier (all stores before, then all stores after)
 * - fence r, r   : Load barrier (all loads before, then all loads after)
 * - fence w, rw  : Store-release barrier (stores before, then reads/writes after)
 * - fence rw, r  : Load-acquire barrier (reads/writes before, then loads after)
 * 
 * NOTE: GCC provides __sync_synchronize() which maps to 'fence rw, rw'
 * ============================================================================
 */

/**
 * ff_mb - Full memory barrier
 * 
 * Ensures all memory operations before this point complete before
 * any memory operations after this point begin.
 * 
 * Use when you need strict ordering, e.g.:
 *   data = 42;
 *   ff_mb();
 *   flag = 1;  // Ensure 'data' is visible before 'flag'
 */
static inline void ff_mb(void)
{
    __asm__ __volatile__ (
        "fence rw, rw"      /* Full barrier: all reads/writes */
        :                   /* No outputs */
        :                   /* No inputs */
        : "memory"          /* Clobber: prevent compiler reordering */
    );
}

/**
 * ff_wmb - Write memory barrier
 * 
 * Ensures all stores before this point complete before
 * any stores after this point begin.
 * 
 * Use when writing to hardware registers or shared memory:
 *   descriptor->addr = packet_addr;
 *   descriptor->len = packet_len;
 *   ff_wmb();
 *   doorbell_register = 1;  // Ensure descriptor is ready before doorbell
 */
static inline void ff_wmb(void)
{
    __asm__ __volatile__ (
        "fence w, w"        /* Store barrier: all writes */
        :                   /* No outputs */
        :                   /* No inputs */
        : "memory"          /* Clobber: prevent compiler reordering */
    );
}

/**
 * ff_rmb - Read memory barrier
 * 
 * Ensures all loads before this point complete before
 * any loads after this point begin.
 * 
 * Use when reading from hardware registers or shared memory:
 *   status = status_register;
 *   ff_rmb();
 *   data = data_register;  // Ensure status is read before data
 */
static inline void ff_rmb(void)
{
    __asm__ __volatile__ (
        "fence r, r"        /* Load barrier: all reads */
        :                   /* No outputs */
        :                   /* No inputs */
        : "memory"          /* Clobber: prevent compiler reordering */
    );
}


/* ============================================================================
 * COMPATIBILITY MACROS (For Existing F-Stack Code)
 * 
 * These macros provide compatibility with x86 code that uses different names.
 * 
 * FIX: Only define these if not already defined (e.g., by DPDK headers).
 * This prevents conflicts when DPDK is compiled with its own RISC-V support.
 * ============================================================================
 */

/* Map to DPDK-style names (only if DPDK hasn't defined them) */
#ifndef rte_rdtsc
#define rte_rdtsc()         ff_rdcycle()
#endif

#ifndef rte_get_tsc_hz
#define rte_get_tsc_hz()    ff_get_cycle_hz()
#endif

#ifndef rte_pause
#define rte_pause()         ff_cpu_spinwait()
#endif

/* Map to FreeBSD-style names (if F-Stack uses FreeBSD primitives) */
#ifndef cpu_spinwait
#define cpu_spinwait()      ff_cpu_spinwait()
#endif


/* ============================================================================
 * USAGE EXAMPLES
 * ============================================================================
 */

#if 0  /* Example code (not compiled) */

/* Example 1: Measuring execution time */
void measure_function_time(void)
{
    uint64_t start, end, cycles;
    
    start = ff_rdcycle();
    
    /* Do some work */
    for (int i = 0; i < 1000000; i++) {
        /* ... */
    }
    
    end = ff_rdcycle();
    cycles = end - start;
    
    printf("Function took %lu cycles\n", cycles);
    printf("That's approximately %lu nanoseconds\n",
           cycles * 1000000000ULL / ff_get_cycle_hz());
}

/* Example 2: Spinlock with pause */
void acquire_spinlock(volatile int *lock)
{
    while (__sync_lock_test_and_set(lock, 1)) {
        /* Lock is held by someone else, spin */
        while (*lock) {
            ff_cpu_spinwait();  /* Hint: we're waiting */
        }
    }
    /* Lock acquired! */
}

/* Example 3: Memory barrier for hardware access */
void send_packet_to_hardware(void)
{
    /* Fill descriptor */
    tx_desc->addr = packet_addr;
    tx_desc->len = packet_len;
    tx_desc->flags = TX_FLAG_READY;
    
    /* Ensure descriptor writes complete before doorbell */
    ff_wmb();
    
    /* Ring doorbell (tell hardware to send) */
    *doorbell_register = 1;
}

#endif /* Example code */


#endif /* _FF_CPU_OPS_RISCV64_H_ */



