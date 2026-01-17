# f-stack-riscv-pmd
A high-performance repository implementing a custom Poll Mode Driver (PMD) to bridge DPDK with proprietary RISC-V FPGA hardware. It features a ported FreeBSD network stack via F-Stack, specifically patched for RISC-V's weak memory ordering to enable zero-copy kernel-bypass for user-space applications.
