# COMPAS NIC DPDK PMD - Handover Package

This directory contains the custom Poll Mode Driver (PMD) developed for the COMPAS NIC on RISC-V. This driver enables DPDK (and thus F-Stack) to allow high-performance packet processing on the FPGA hardware.

## 📂 Code Location
**Path**: `drivers/net/compas/`

## 🧩 Key Components

### 1. `compas_ethdev.c` (Main Driver Logic)
*   **Initialization**: 
    *   `eth_compas_dev_init()`: Probes the PCI device and maps the BAR0 (Register space) and BAR1 (Doorbell).
    *   Sets up the MAC address.
*   **Data Path**:
    *   `compas_xmit_pkts()`: TX function. Converts `rte_mbuf` packets into hardware descriptors, writes them to the TX ring, and rings the Doorbell.
    *   `compas_recv_pkts()`: RX function. Polls the RX ring for "Done" descriptors, converts them back to `rte_mbuf`, and replenishes the ring.
*   **Memory Ordering**: 
    *   Uses specialized RISC-V `fence` instructions (via `rte_io_wmb()`, `rte_io_rmb()`) to ensure the FPGA sees descriptor updates in the correct order.

### 2. `compas_hw.h` (Hardware Interface)
*   **Register Map**: Defines offsets for hardware registers (e.g., `REG_TX_BASE`, `REG_RX_BASE`, `REG_DOORBELL`).
*   **Descriptor Format**: Defines the `compas_desc` struct (Address, Length, Flags) that the hardware DMA engine understands.

### 3. Build Integration
*   **`meson.build`**: Meson build script to register the driver with DPDK's build system.
*   **`version.map`**: Exports the necessary symbols.

## 🚀 How to Use
1.  Place the `compas` directory into `dpdk/drivers/net/`.
2.  Add `compas` to `dpdk/drivers/net/meson.build` to ensure it's picked up.
3.  Rebuild DPDK with `-Ddrivers=net/compas`.
4.  Bind your FPGA device to `vfio-pci` or `uio_pci_generic`.
5.  Run F-Stack/DPDK apps (they will auto-detect the NIC).
