# FPGA Flashing & RISC-V Access Guide

> **Note**: This guide assumes you have SSH access to the **host machine** (where the FPGA is attached) and `sudo` privileges. Host names and paths are environment-specific.

## 1. Bitstream Flashing

Before running any RISC-V software, the FPGA must be programmed with the correct bitstream that contains the RISC-V SoC and the NIC design.

**Location**: Environment-specific (e.g. a shared path on the host such as `/path/to/riscv-nic-bitstream`).

```bash
# 1. Navigate to the bitstream directory (use your site's path)
cd /path/to/riscv-nic-bitstream

# 2. Run the programming script
sudo ./program_fpga.sh
```

> **Warning**: If this is the first time the FPGA is being programmed with a PCIe design after a cold boot, the host machine may hang or require a reboot to enumerate the PCI bus.
>
> If the machine hangs, reboot it via IPMI (see below). If it completes, you can verify flashing by checking if the UART devices appear (`ls /dev/ttyUSB*`).

---

## 2. Connecting to RISC-V Console

The RISC-V system exposes a serial console over USB UART.

```bash
# Connect using 'screen'
sudo screen /dev/ttyUSB1 115200
```

- **Login / password**: Use the credentials provided for your environment.
- To exit the screen session: `Ctrl-A` then `k` then `y`.

---

## 3. Booting & Driver Loading

Once connected via screen, the system should boot into Linux. If you are stuck at a bootloader prompt, you may need to load the image manually (refer to your platform’s NIC driver docs), but typically `program_fpga.sh` handles the image load.

### Loading the Driver

Once logged into the RISC-V shell:

```bash
# Insert the kernel driver (if testing kernel networking)
insmod nic_driver.ko

# OR, if running F-Stack/DPDK:
# Ensure the kernel driver is UNLOADED or unbound so DPDK can take over.
```

### Network Setup (Host ↔ FPGA)

The FPGA’s NIC is physically connected to a host-side interface (e.g. 10G). Configure addresses as needed for your network.

1. **On RISC-V (guest)**:
   ```bash
   ifconfig eth0 <RISC-V_IP> up
   ```
2. **On host**:
   ```bash
   sudo ifconfig <host_fpga_interface> <host_IP> up
   ```
3. **Test**:
   ```bash
   ping <host_IP>
   ```

---

## 4. Emergency Procedures (IPMI)

If the host becomes unresponsive (wedged) after a bad flash or PCIe error:

1. Use your site’s **IPMI / BMC URL** and credentials.
2. In the remote control UI, use **Power Control** to issue a **Reset** or **Power Cycle**.

---

## References

- Your platform’s **NIC driver** and **Linux RISC-V** documentation (bitstream layout, device tree, driver binding).
