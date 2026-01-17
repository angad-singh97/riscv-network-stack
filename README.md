# F-Stack RISC-V PMD & Port

This repository houses the custom software components required to run F-Stack (and DPDK) on the COMPAS Lab RISC-V FPGA platform. It features a custom Poll Mode Driver (PMD) for the hardware NIC and a comprehensive patch set to port the FreeBSD-based F-Stack library to the RISC-V architecture.

## 📂 Project Structure

This repository is divided into two main components:

- **`COMPAS_PMD/`**: The custom DPDK driver for the FPGA network interface.
- **`FSTACK_RISCV_PORT/`**: The set of patches and new files required to port F-Stack to RISC-V.

---

## 🔧 COMPAS NIC PMD (`COMPAS_PMD/`)

This directory contains `drivers/net/compas/`, a custom DPDK Poll Mode Driver developed for the COMPAS NIC. This driver bridges the gap between the F-Stack application and the FPGA hardware, enabling high-performance, kernel-bypass packet processing.

### Key Components
*   **Initialization**: Probes the PCI device, maps BARs (Registers & Doorbell), and configures the MAC address.
*   **Data Path**: 
    *   **TX**: Converts `rte_mbuf` packets into hardware-specific descriptors and signals the Doorbell.
    *   **RX**: Polls the RX ring for completed packets and converts them back to `rte_mbuf`.
*   **Memory Ordering**: Implements critical RISC-V `fence` instructions (via `rte_io_wmb`/`rte_io_rmb`) to enforce correct descriptor update ordering on the weakly-ordered RISC-V architecture.

### Documentation
See [COMPAS_PMD/PMD_DOCUMENTATION.md](COMPAS_PMD/PMD_DOCUMENTATION.md) for detailed implementation notes and integration steps.

---

## 🛠️ F-Stack RISC-V Port (`FSTACK_RISCV_PORT/`)

This directory contains the necessary modifications to port the F-Stack library (based on FreeBSD 11.0) to the RISC-V architecture. It addresses build system incompatibilities, missing architecture-specific code, and kernel header fixes.

### Key Modifications
*   **Build System**: Patched `lib/Makefile` to support variable-based toolchain commands (e.g., `${CC}`, `${LD}`) for cross-compilation.
*   **Architecture Support**:
    *   **`ff_cpu_ops.h`**: Implements RISC-V specific CPU operations like `ff_rdcycle()` (cycle counter) and `pause` instructions.
    *   **`arch_ctx.S`**: Assembly implementation for low-level context switching (register saving/restoring) required by F-Stack's micro-threading.
*   **FreeBSD Header Fixes**: 
    *   Fixed incomplete `struct syscall_args` definitions.
    *   added BSD-style byte-order macros (`BYTE_ORDER`, `__htonl`, etc.) to `endian.h`.
    *   Resolved `in_cksum` prototype conflicts.

### Documentation
See [FSTACK_RISCV_PORT/PORT_DOCUMENTATION.md](FSTACK_RISCV_PORT/PORT_DOCUMENTATION.md) for a full file manifest and application instructions.

---

## 🚀 Getting Started

To use this codebase:

1.  **Integrate the PMD**: Copy `COMPAS_PMD/drivers/net/compas` into your DPDK source tree at `drivers/net/` and rebuild DPDK.
2.  **Apply the Port**: Overlay the contents of `FSTACK_RISCV_PORT/` onto your `f-stack` root directory to apply the RISC-V patches.
3.  **Build**: 
    *   **DPDK**: Use the provided cross-compilation file when configuring the build with meson:
        ```bash
        meson setup build --cross-file riscv_cross.txt -Ddrivers=net/compas
        ```
    *   **Configuration**: 
        *   Edit `f-stack.conf` to match your network environment (IP address, gateway, etc.) and copy it to the directory where you run your F-Stack application.
        *   If running Nginx, use the provided `nginx.conf` as a reference for F-Stack specific directives (e.g., `fstack_conf`, `worker_processes` matching lcore mask).
    *   **F-Stack**: Follow the standard F-Stack build procedures using your RISC-V toolchain.


