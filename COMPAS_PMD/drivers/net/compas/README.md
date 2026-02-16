# Custom RISC-V NIC PMD for DPDK

## Overview

This is a DPDK Poll Mode Driver (PMD) for a custom RISC-V NIC based on Xilinx AXI DMA in Scatter-Gather mode. The driver is ported from the Linux kernel driver and provides high-performance userspace packet processing.

## Hardware Architecture

- **DMA Engine:** Xilinx AXI DMA (Scatter-Gather mode)
- **TX Channel:** MM2S (Memory-Mapped to Stream)
- **RX Channel:** S2MM (Stream to Memory-Mapped)
- **Addressing:** 64-bit IOVA support
- **Descriptor Ring:** 1024 entries each (TX/RX)
- **Buffer Size:** 2048 bytes

## Features

- ✅ Single TX/RX queue support
- ✅ Scatter-Gather descriptor management
- ✅ Tail-pointer doorbell mechanism
- ✅ DMA error detection and reporting
- ✅ Statistics collection
- ✅ Debug descriptor dump (compile-time option)
- ⚠️ Single-segment packets only (multi-segment support planned)
- ⚠️ Polling mode only (interrupt support planned)

## Building

### Prerequisites

- DPDK 22.11 or later
- RISC-V toolchain (for cross-compilation)
- Root access (for /dev/mem) or vfio-platform setup

### Compilation

```bash
cd f-stack-dev/dpdk

# Standard build
meson build
ninja -C build

# Debug build (enables descriptor dumps)
meson build -Dc_args="-DCOMPAS_DEBUG"
ninja -C build
```

## Device Binding

### Option 1: Direct /dev/mem Access (Testing)

No binding needed. The PMD will use `/dev/mem` to map MMIO regions.

**Requirements:**
- Root privileges
- Kernel with CONFIG_DEVMEM enabled

### Option 2: vfio-platform (Production - Planned)

```bash
# Unbind from kernel driver (use your device compatible string)
echo "<compatible_string>" > /sys/bus/platform/drivers/<platform_driver>/unbind

# Bind to vfio-platform
echo "vfio-platform" > /sys/bus/platform/devices/<device>/driver_override
echo "<device>" > /sys/bus/platform/drivers/vfio-platform/bind

# Find IOMMU group
ls -l /sys/bus/platform/devices/<device>/iommu_group
```

**Note:** vfio-platform support is not yet implemented in the PMD. Use /dev/mem for now.

## Usage

### Basic testpmd Example

```bash
# Start testpmd with the custom PMD
sudo ./build/app/dpdk-testpmd \
    --vdev=net_compas0,mmio_addr=0x40010000,mmio_size=0x10000 \
    -- -i

# In testpmd prompt
testpmd> show port info 0
testpmd> set fwd io
testpmd> start
testpmd> show port stats 0
testpmd> stop
```

### PMD Arguments

| Argument | Type | Default | Description |
|----------|------|---------|-------------|
| `mmio_addr` | uint64 | 0x40010000 | MMIO base address |
| `mmio_size` | uint64 | 0x10000 | MMIO region size (64KB) |
| `vfio_path` | string | none | vfio device path (not implemented) |

### Example Configurations

**Single NIC:**
```bash
--vdev=net_compas0,mmio_addr=0x40010000
```

**Second NIC (if available):**
```bash
--vdev=net_compas1,mmio_addr=0x40050000
```

**Custom MMIO size:**
```bash
--vdev=net_compas0,mmio_addr=0x40010000,mmio_size=0x20000
```

## Application Integration

### DPDK API Usage

```c
#include <rte_ethdev.h>

// Initialize EAL with vdev
char *argv[] = {
    "myapp",
    "--vdev=net_compas0,mmio_addr=0x40010000",
    NULL
};
rte_eal_init(argc, argv);

// Get port ID
uint16_t port_id = 0;  // First device

// Configure port
struct rte_eth_conf port_conf = {0};
rte_eth_dev_configure(port_id, 1, 1, &port_conf);

// Setup queues
rte_eth_rx_queue_setup(port_id, 0, 1024, 0, NULL, mbuf_pool);
rte_eth_tx_queue_setup(port_id, 0, 1024, 0, NULL);

// Start device
rte_eth_dev_start(port_id);

// RX/TX burst
struct rte_mbuf *rx_pkts[32];
uint16_t nb_rx = rte_eth_rx_burst(port_id, 0, rx_pkts, 32);

uint16_t nb_tx = rte_eth_tx_burst(port_id, 0, tx_pkts, nb_pkts);
```

## Register Map

### TX (MM2S) Registers

| Offset | Name | Description |
|--------|------|-------------|
| 0x00 | MM2S_DMACR | DMA Control Register |
| 0x04 | MM2S_DMASR | DMA Status Register |
| 0x08 | MM2S_CURDESC | Current Descriptor (Low) |
| 0x0c | MM2S_CURDESC_MSB | Current Descriptor (High) |
| 0x10 | MM2S_TAILDESC | Tail Descriptor (Low) - **Doorbell** |
| 0x14 | MM2S_TAILDESC_MSB | Tail Descriptor (High) |

### RX (S2MM) Registers

| Offset | Name | Description |
|--------|------|-------------|
| 0x30 | S2MM_DMACR | DMA Control Register |
| 0x34 | S2MM_DMASR | DMA Status Register |
| 0x38 | S2MM_CURDESC | Current Descriptor (Low) |
| 0x3c | S2MM_CURDESC_MSB | Current Descriptor (High) |
| 0x40 | S2MM_TAILDESC | Tail Descriptor (Low) - **Doorbell** |
| 0x44 | S2MM_TAILDESC_MSB | Tail Descriptor (High) |

## Descriptor Format

```c
struct compas_sg_desc {
    uint32_t nxtdesc;         // Next descriptor address (low)
    uint32_t nxtdesc_msb;     // Next descriptor address (high)
    uint32_t buff_addr;       // Buffer address (low)
    uint32_t buff_addr_msb;   // Buffer address (high)
    uint32_t reserved1;
    uint32_t reserved2;
    uint32_t ctrl;            // Control: buff_len[25:0] | eof | sof
    uint32_t status;          // Status: bytes[25:0] | rxeof | rxsof | cmplt
    uint32_t app[5];          // Application-specific
    uint32_t pad[3];          // Padding to 64 bytes
};
```

### Control Field (TX)
- `[25:0]` - Buffer length
- `[26]` - EOF (End of Frame)
- `[27]` - SOF (Start of Frame)

### Status Field (RX)
- `[25:0]` - Bytes transferred
- `[26]` - RX EOF
- `[27]` - RX SOF
- `[31]` - Completion bit (set by hardware)

## Fast Path Operation

### TX Path (`compas_xmit_pkts`)

1. **Reclaim:** Poll `status.Cmplt` bit on tail descriptors, free mbufs
2. **Check space:** Calculate free descriptors
3. **Enqueue:** Write buffer IOVA, length, SOF/EOF flags
4. **Doorbell:** Write `MM2S_TAILDESC` with last descriptor IOVA
5. **Barrier:** `rte_wmb()` before doorbell write

### RX Path (`compas_recv_pkts`)

1. **Poll:** Check `status.Cmplt` bit on head descriptors
2. **Extract:** Read packet length from `status.bytes`
3. **Deliver:** Set mbuf metadata, pass to application
4. **Refill:** Allocate new mbufs, map to descriptors
5. **Doorbell:** Write `S2MM_TAILDESC` with last refilled descriptor IOVA
6. **Barrier:** `rte_wmb()` before doorbell write

## Troubleshooting

### Device Not Found
```
Error: Failed to open /dev/mem: Permission denied
```
**Solution:** Run with `sudo` or configure vfio-platform

### DMA Halted
```
Error: MM2S DMA halted after start
```
**Check:**
- MMIO address is correct
- Hardware is powered and initialized
- No conflicting kernel driver bound

### No RX Packets
```
testpmd> show port stats 0
RX-packets: 0
```
**Check:**
- Link partner is sending traffic
- RX descriptors are properly initialized
- S2MM_TAILDESC was written during start
- Check `dmesg` for DMA errors

### TX Stalls
```
testpmd> show port stats 0
TX-packets: 0
```
**Check:**
- TX descriptors have free space
- MM2S_TAILDESC doorbell is being written
- DMA engine is not halted (check DMASR)

### Debug Mode

Enable debug output:
```bash
# Recompile with debug (define COMPAS_DEBUG if your build supports it)
meson configure build -Dc_args="-DCOMPAS_DEBUG"
ninja -C build

# Run with debug log level
sudo ./build/app/dpdk-testpmd --log-level=pmd.net.compas:debug \
    --vdev=net_compas0,mmio_addr=0x40010000 -- -i
```

## Performance Tuning

### Descriptor Ring Size
Currently fixed at 1024. To change, edit `compas_hw.h`:
```c
#define COMPAS_NUM_RX_DESC  2048  // Increase for burst traffic
#define COMPAS_NUM_TX_DESC  2048
```

### Buffer Size
Currently fixed at 2048 bytes. To change:
```c
#define COMPAS_RX_BUF_SIZE  4096  // For jumbo frames
```

### Batch Processing
The PMD supports burst operations. Use larger burst sizes:
```c
struct rte_mbuf *pkts[64];  // Increase from 32
uint16_t nb_rx = rte_eth_rx_burst(port_id, 0, pkts, 64);
```

## Known Limitations

1. **Single queue only:** Multi-queue support not implemented
2. **Single segment:** Multi-segment packets not supported
3. **Polling only:** Interrupt-driven mode not implemented
4. **No offloads:** Checksum, TSO, etc. not supported
5. **No vfio-platform:** Currently requires /dev/mem

## References

- Kernel driver: `nic.c`, `nic.h`
- Xilinx AXI DMA: [PG021](https://docs.amd.com/r/en-US/pg021_axi_dma)
- DPDK PMD Guide: [DPDK Documentation](https://doc.dpdk.org/guides/prog_guide/poll_mode_drv.html)

## License

BSD-3-Clause (same as DPDK)

## Authors

Kernel driver and DPDK PMD port: see repository history and project report.

## Support

For issues and questions:
1. Check `dmesg` for kernel/hardware errors
2. Enable debug mode for detailed logs
3. Verify MMIO address matches device tree
4. Test with kernel driver first to verify hardware



