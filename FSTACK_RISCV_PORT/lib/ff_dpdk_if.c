/*
 * F-Stack RISC-V Port - Single Process Patch
 * Corresponds to Report Chapter 6.2 "The Code-Level Crises"
 *
 * This file contains the modified initialization logic to support
 * single-process execution (used heavily in debugging) by handling
 * uninitialized configuration variables.
 */

#include "ff_config.h"
#include "ff_dpdk_if.h"

// ... (Standard F-Stack Includes) ...

int
ff_dpdk_init(int argc, char *argv[])
{
    // ... (standard logic) ...

    /* 
     * COMPAS LAB PATCH [1/2]: Single Process Defaulting
     * If running in single-process mode (debug), these values might be 0/-1.
     * We force them to valid defaults to prevent "invalid proc_id" aborts.
     */
    if (ff_global_cfg.dpdk.nb_procs < 1) {
        ff_global_cfg.dpdk.nb_procs = 1;
    }

    if (ff_global_cfg.dpdk.proc_id < 0) {
        ff_global_cfg.dpdk.proc_id = 0;
    }

    /*
     * COMPAS LAB PATCH [2/2]: Fallback Lcore Allocation
     * If the config loader failed to allocate the lcore array, we allocate
     * a minimal fallback to prevent the segmentation fault at init_lcore_conf().
     */
    if (ff_global_cfg.dpdk.proc_lcore == NULL) {
        // Defensive: Allocate fallback array for 1 process
        ff_global_cfg.dpdk.proc_lcore = malloc(sizeof(uint16_t) * 1);
        
        if (ff_global_cfg.dpdk.proc_lcore != NULL) {
            // Hardcode to a safe core (e.g. 14 from our f-stack.conf)
            ff_global_cfg.dpdk.proc_lcore[0] = 14; 
        }
    }

    // ... (continue standard initialization) ...
    
    return 0;
}
