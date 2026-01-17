# F-Stack RISC-V Port - Handover Package

This directory contains the specific files that were modified or created to port F-Stack to the RISC-V architecture. To apply these changes to a fresh F-Stack codebase, simply overwrite the corresponding files with these versions.

## 📂 File Manifest & Explanations

### 1. Build System
*   **`lib/Makefile`**: 
    *   **Change**: Patched to use variable-based toolchain commands (`${CC}`, `${AR}`, `${LD}`, etc.) instead of hardcoded x86 tools (`ar`, `ld`). 
    *   **Purpose**: Enables the usage of the RISC-V cross-compilation toolchain (e.g., `riscv64-linux-gnu-gcc`).

### 2. Architecture Support (New Files)
*   **`lib/arch/riscv64/ff_cpu_ops.h`**: 
    *   **Change**: Created new file.
    *   **Purpose**: Implements RISC-V specific CPU operations:
        *   `ff_rdcycle()`: Reads the `cycle` CSR for timing.
        *   `ff_cpu_spinwait()`: Uses `pause` hint (or `nop`) to save power during spinlocks.
        *   Memory barriers (`fence` instructions) for strict ordering.
*   **`adapter/micro_thread/arch_ctx.S`**: 
    *   **Change**: Created/Modified for RISC-V assembly.
    *   **Purpose**: Implements low-level context switching logic (saving/restoring `s0`-`s11`, `ra`, `sp`, and FPU registers) required by F-Stack's micro-threading model.
    *   **`lib/ff_dpdk_if.c`**:
    *   **Change**: Patched initialization logic.
    *   **Purpose**: Fixes "Single-Process Validation Failure" (Report Ch 6.2) by handling uninitialized `nb_procs`/`proc_id` and creating fallback `proc_lcore` allocation.

### 3. FreeBSD Header Fixes
*   **`freebsd/sys/proc.h`**: 
    *   **Change**: Added full definition of `struct syscall_args`.
    *   **Purpose**: Fixes "incomplete type" compilation errors in kernel files (`ff_kern_*.c`) where `struct thread` relies on the size of `syscall_args`.
*   **`freebsd/riscv/include/endian.h`**: 
    *   **Change**: Added BSD-style byte-order macros (`BYTE_ORDER`, `LITTLE_ENDIAN`, `BIG_ENDIAN`) and network conversion macros (`__htonl`, `__htons`, etc.).
    *   **Purpose**: Fixes "duplicate member" errors in `netinet/tcp.h` and missing symbol errors in routing code.
*   **`freebsd/riscv/include/in_cksum.h`**: 
    *   **Change**: Changed `in_cksum` from a macro alias to a function prototype.
    *   **Purpose**: Resolves conflicts with the portable C implementation of checksumming.

### 4. Source Fixes
*   **`freebsd/netinet/in_cksum.c`**: 
    *   **Change**: Added necessary includes (`sys/systm.h`, `machine/in_cksum.h`).
    *   **Purpose**: Ensures the checksum function compiles correctly with the updated prototype.

## 🚀 How to Apply
1.  Copy this directory structure over your `f-stack-dev` root.
2.  Set your environment variables (e.g., `FF_PATH` or `RTE_SDK` if required by your specific build setup).

3.  Run `make` in `lib/`.
