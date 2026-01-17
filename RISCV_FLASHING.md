# FPGA Flashing & RISC-V Access Guide

> **Note**: This guide assumes you have SSH access to `murphys` (Host Machine) and `sudo` privileges.

## 1. Bitstream Flashing

Before running any RISC-V software, the FPGA must be programmed with the correct bitstream that contains the RISC-V SoC and the NIC design.

**Location**: `/var/services/homes/hqmai/riscv-nic-bitstream`

```bash
# 1. Navigate to the bitstream directory
cd /var/services/homes/hqmai/riscv-nic-bitstream

# 2. Run the programming script
sudo ./program_fpga.sh
```

> **Warning**: If this is the first time the FPGA is being programmed with a PCIe design after a cold boot, the host machine (`murphys`) may hang or require a reboot to enumerate the PCI bus.
>
> If the machine hangs, reboot it via IPMI (see below). If it completes, you can verify flashing by checking if the UART devices appear (`ls /dev/ttyUSB*`).

---

## 2. Connecting to RISC-V Console

The RISC-V system exposes a serial console over USB UART.

```bash
# Connect using 'screen'
sudo screen /dev/ttyUSB1 115200
```

*   **Login**: `root`
*   **Password**: `fpga`

To exit the screen session: `Ctrl-A` then `k` then `y`.

---

## 3. Booting & Driver Loading

Once connected via screen, the system should boot into Linux. If you are stuck at a bootloader prompt, you may need to load the image manually (refer to `nic-driver` repo docs), but typically `program_fpga.sh` handles the image load.

### Loading the Driver
Once logged into the RISC-V Shell:

```bash
# Insert the kernel driver (if testing kernel networking)
insmod nic_driver.ko

# OR, if running F-Stack/DPDK:
# Ensure the kernel driver is UNLOADED or unbound so DPDK can take over.
```

### Network Setup (Host <-> FPGA)
The FPGA's NIC is physically connected to a 10G interface on `murphys`.

1.  **On RISC-V (Guest)**:
    ```bash
    ifconfig eth0 192.168.1.2 up
    ```
2.  **On Murphys (Host)**:
    ```bash
    sudo ifconfig onfpga0 192.168.1.1 up
    ```
3.  **Test**:
    ```bash
    ping 192.168.1.1
    ```

---

## 4. Emergency Procedures (IPMI)

If `murphys` becomes unresponsive (wedged) after a bad flash or PCIe error:

1.  **URL**: `https://10.22.18.21`
2.  **User/Pass**: `ADMIN` / `ADMIN`
3.  **Action**: Use the "Remote Control" > "Power Control" menu to issue a **Reset** or **Power Cycle**.

---

## 📚 References
*   [COMPAS-Lab/nic-driver README](https://github.com/COMPAS-Lab/nic-driver/blob/master/README.md)
*   [COMPAS-Lab/nic-driver Linux RISC-V Guide](https://github.com/COMPAS-Lab/nic-driver/blob/master/linux_riscv/README.md)
