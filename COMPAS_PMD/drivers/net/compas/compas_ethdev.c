/* SPDX-License-Identifier: BSD-3-Clause */

#include <stdint.h>
#include <stdlib.h>   /* FIX: For strtoull */
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <errno.h>

#include <rte_eal.h>
#include <rte_ethdev.h>
#include <ethdev_driver.h>
#include <ethdev_vdev.h>
#include <rte_malloc.h>
#include <rte_memzone.h>
#include <rte_mbuf.h>
#include <bus_vdev_driver.h>
#include <rte_kvargs.h>
#include <rte_log.h>

#include "compas_hw.h"

RTE_LOG_REGISTER_DEFAULT(compas_logtype, NOTICE);

#define PMD_LOG(level, fmt, args...) \
    rte_log(RTE_LOG_ ## level, compas_logtype, \
        "%s(): " fmt "\n", __func__, ##args)

/* Per-queue state */
struct compas_rx_queue {
    struct rte_mempool *mb_pool;
    struct compas_sg_desc *desc_ring;   /* Virtual address */
    rte_iova_t desc_ring_iova;          /* Physical/IOVA address */
    struct rte_mbuf **sw_ring;          /* Software ring of mbufs */
    uint16_t nb_desc;
    uint16_t head;                      /* Next descriptor to check */
    uint16_t tail;                      /* Last descriptor given to HW */
    uint16_t port_id;                   /* Port ID for mbuf */
    uint64_t rx_pkts;
    uint64_t rx_bytes;
    volatile void *mmio_base;
};

struct compas_tx_queue {
    struct compas_sg_desc *desc_ring;
    rte_iova_t desc_ring_iova;
    struct rte_mbuf **sw_ring;
    uint16_t nb_desc;
    uint16_t head;                      /* Next descriptor to fill */
    uint16_t tail;                      /* Next descriptor to reclaim */
    uint64_t tx_pkts;
    uint64_t tx_bytes;
    volatile void *mmio_base;
};

/* Device private data */
struct compas_adapter {
    volatile void *mmio_base;           /* Mapped MMIO region */
    size_t mmio_size;
    int vfio_fd;                        /* vfio device fd */
    struct compas_rx_queue *rx_queues[COMPAS_MAX_RX_QUEUES];
    struct compas_tx_queue *tx_queues[COMPAS_MAX_TX_QUEUES];
    struct rte_ether_addr mac_addr;
};

/* ========== Debug Functions ========== */

#ifdef COMPAS_DEBUG
static void
compas_dump_desc(struct compas_sg_desc *desc, const char *type)
{
    PMD_LOG(DEBUG, "=== %s Descriptor ===", type);
    PMD_LOG(DEBUG, "  nxtdesc: 0x%x_%08x", desc->nxtdesc_msb, desc->nxtdesc);
    PMD_LOG(DEBUG, "  buff_addr: 0x%x_%08x", desc->buff_addr_msb, desc->buff_addr);
    PMD_LOG(DEBUG, "  ctrl: 0x%08x (len=%u, sof=%u, eof=%u)",
            desc->ctrl, desc->ctrl & 0x3FFFFFF,
            !!(desc->ctrl & COMPAS_DESC_CTRL_TXSOF),
            !!(desc->ctrl & COMPAS_DESC_CTRL_TXEOF));
    PMD_LOG(DEBUG, "  status: 0x%08x (bytes=%u, cmplt=%u)",
            desc->status, desc->status & 0x3FFFFFF,
            !!(desc->status & COMPAS_DESC_STATUS_CMPLT));
}
#else
#define compas_dump_desc(desc, type) do {} while (0)
#endif

/* ========== Hardware Init/Control Functions ========== */

static int
compas_hw_reset(struct compas_adapter *adapter)
{
    volatile void *base = adapter->mmio_base;
    
    /* Soft reset both DMA engines (from kernel init_regs)
     * RISC-V FIX: Use ordered writes to ensure reset bits are set */
    compas_write32_ordered(base, COMPAS_MM2S_DMACR, COMPAS_DMACR_RESET);
    compas_write32_ordered(base, COMPAS_S2MM_DMACR, COMPAS_DMACR_RESET);
    
    /* Full barrier: ensure reset is complete before delay */
    compas_io_mb();
    rte_delay_ms(10);
    
    /* Clear status registers - use ordered writes */
    compas_write32_ordered(base, COMPAS_MM2S_DMASR, 0xFFFFFFFF);
    compas_write32_ordered(base, COMPAS_S2MM_DMASR, 0xFFFFFFFF);
    
    /* Ensure clears complete before returning */
    compas_io_fence();
    
    return 0;
}

static int
compas_hw_start(struct compas_adapter *adapter)
{
    volatile void *base = adapter->mmio_base;
    uint32_t dmacr;
    uint32_t dmasr;
    
    /* Enable error interrupts (we'll poll in userspace, but set the bits) 
     * RISC-V FIX: Use ordered writes to ensure MM2S completes before S2MM */
    dmacr = COMPAS_DMACR_ErrIRQEn | COMPAS_DMACR_IOCIRQEn;
    compas_write32_ordered(base, COMPAS_MM2S_DMACR, dmacr);
    compas_write32_ordered(base, COMPAS_S2MM_DMACR, dmacr);
    
    /* Start both DMA engines (set RS bit)
     * RISC-V FIX: Ensure config writes complete before setting RS bit */
    compas_io_fence();
    
    dmacr |= COMPAS_DMACR_RS;
    compas_write32_ordered(base, COMPAS_MM2S_DMACR, dmacr);
    compas_write32_ordered(base, COMPAS_S2MM_DMACR, dmacr);
    
    /* RISC-V FIX: Full I/O barrier before reading status.
     * Ensures RS writes complete before we check HALTED bit.
     * Old code used rte_wmb() which doesn't order I/O-to-I/O on RISC-V. */
    compas_io_mb();
    
    /* Check not halted - use acquire read to order with subsequent accesses */
    dmasr = compas_read32_acquire(base, COMPAS_MM2S_DMASR);
    if (dmasr & COMPAS_DMASR_HALTED) {
        PMD_LOG(ERR, "MM2S DMA halted after start (DMASR=0x%x)", dmasr);
        return -1;
    }
    dmasr = compas_read32_acquire(base, COMPAS_S2MM_DMASR);
    if (dmasr & COMPAS_DMASR_HALTED) {
        PMD_LOG(ERR, "S2MM DMA halted after start (DMASR=0x%x)", dmasr);
        return -1;
    }
    
    return 0;
}

static void
compas_hw_stop(struct compas_adapter *adapter)
{
    volatile void *base = adapter->mmio_base;
    uint32_t dmacr;
    
    /* Clear RS bit to stop DMA
     * RISC-V FIX: Use acquire reads and ordered writes */
    dmacr = compas_read32_acquire(base, COMPAS_MM2S_DMACR);
    dmacr &= ~COMPAS_DMACR_RS;
    compas_write32_ordered(base, COMPAS_MM2S_DMACR, dmacr);
    
    dmacr = compas_read32_acquire(base, COMPAS_S2MM_DMACR);
    dmacr &= ~COMPAS_DMACR_RS;
    compas_write32_ordered(base, COMPAS_S2MM_DMACR, dmacr);
    
    /* Ensure DMA stop completes */
    compas_io_mb();
}

/* ========== RX Queue Setup ========== */

static int
compas_rx_queue_setup(struct rte_eth_dev *dev, uint16_t queue_id,
                      uint16_t nb_desc, unsigned int socket_id,
                      const struct rte_eth_rxconf *rx_conf __rte_unused,
                      struct rte_mempool *mb_pool)
{
    struct compas_adapter *adapter = dev->data->dev_private;
    struct compas_rx_queue *rxq;
    const struct rte_memzone *mz;
    char mz_name[RTE_MEMZONE_NAMESIZE];
    uint32_t i;
    rte_iova_t next_desc_iova;
    
    if (queue_id >= COMPAS_MAX_RX_QUEUES)
        return -EINVAL;
    
    /* Allocate queue structure */
    rxq = rte_zmalloc_socket("compas_rxq", sizeof(*rxq), 
                             RTE_CACHE_LINE_SIZE, socket_id);
    if (!rxq)
        return -ENOMEM;
    
    rxq->nb_desc = COMPAS_NUM_RX_DESC;
    rxq->mb_pool = mb_pool;
    rxq->mmio_base = adapter->mmio_base;
    rxq->port_id = dev->data->port_id;
    
    /* Allocate descriptor ring (must be physically contiguous) */
    snprintf(mz_name, sizeof(mz_name), "compas_rx_desc_%u_%u",
             dev->data->port_id, queue_id);
    mz = rte_memzone_reserve_aligned(mz_name,
                                     rxq->nb_desc * sizeof(struct compas_sg_desc),
                                     socket_id,
                                     RTE_MEMZONE_IOVA_CONTIG,
                                     RTE_CACHE_LINE_SIZE);
    if (!mz) {
        rte_free(rxq);
        return -ENOMEM;
    }
    
    rxq->desc_ring = (struct compas_sg_desc *)mz->addr;
    rxq->desc_ring_iova = mz->iova;
    memset(rxq->desc_ring, 0, rxq->nb_desc * sizeof(struct compas_sg_desc));
    
    /* Link descriptors in a ring (from kernel init_desc) */
    for (i = 0; i < rxq->nb_desc - 1; i++) {
        next_desc_iova = rxq->desc_ring_iova + (i + 1) * sizeof(struct compas_sg_desc);
        rxq->desc_ring[i].nxtdesc = COMPAS_ADDR_LO(next_desc_iova);
        rxq->desc_ring[i].nxtdesc_msb = COMPAS_ADDR_HI(next_desc_iova);
    }
    /* Last descriptor points back to first */
    rxq->desc_ring[i].nxtdesc = COMPAS_ADDR_LO(rxq->desc_ring_iova);
    rxq->desc_ring[i].nxtdesc_msb = COMPAS_ADDR_HI(rxq->desc_ring_iova);
    
    /* Pre-set buffer length in all RX descriptors (from kernel init_desc line 160) */
    for (i = 0; i < rxq->nb_desc; i++) {
        rxq->desc_ring[i].ctrl = COMPAS_RX_BUF_SIZE;
    }
    
    /* Allocate software ring for mbuf pointers */
    rxq->sw_ring = rte_zmalloc_socket("compas_rx_sw_ring",
                                      rxq->nb_desc * sizeof(struct rte_mbuf *),
                                      RTE_CACHE_LINE_SIZE, socket_id);
    if (!rxq->sw_ring) {
        rte_memzone_free(mz);
        rte_free(rxq);
        return -ENOMEM;
    }
    
    rxq->head = 0;
    rxq->tail = 0;
    
    adapter->rx_queues[queue_id] = rxq;
    dev->data->rx_queues[queue_id] = rxq;
    
    PMD_LOG(INFO, "RX queue %u setup: %u descriptors at IOVA 0x%lx",
            queue_id, rxq->nb_desc, rxq->desc_ring_iova);
    
    return 0;
}

static void
compas_rx_queue_release(struct rte_eth_dev *dev, uint16_t qid)
{
    struct compas_rx_queue *rxq = dev->data->rx_queues[qid];
    uint16_t i;
    
    if (!rxq)
        return;
    
    /* Free any held mbufs */
    for (i = 0; i < rxq->nb_desc; i++) {
        if (rxq->sw_ring[i]) {
            rte_pktmbuf_free(rxq->sw_ring[i]);
            rxq->sw_ring[i] = NULL;
        }
    }
    
    rte_free(rxq->sw_ring);
    /* Descriptor ring freed by memzone cleanup */
    rte_free(rxq);
}

/* ========== TX Queue Setup ========== */

static int
compas_tx_queue_setup(struct rte_eth_dev *dev, uint16_t queue_id,
                      uint16_t nb_desc, unsigned int socket_id,
                      const struct rte_eth_txconf *tx_conf __rte_unused)
{
    struct compas_adapter *adapter = dev->data->dev_private;
    struct compas_tx_queue *txq;
    const struct rte_memzone *mz;
    char mz_name[RTE_MEMZONE_NAMESIZE];
    uint32_t i;
    rte_iova_t next_desc_iova;
    
    if (queue_id >= COMPAS_MAX_TX_QUEUES)
        return -EINVAL;
    
    txq = rte_zmalloc_socket("compas_txq", sizeof(*txq),
                             RTE_CACHE_LINE_SIZE, socket_id);
    if (!txq)
        return -ENOMEM;
    
    txq->nb_desc = COMPAS_NUM_TX_DESC;
    txq->mmio_base = adapter->mmio_base;
    
    snprintf(mz_name, sizeof(mz_name), "compas_tx_desc_%u_%u",
             dev->data->port_id, queue_id);
    mz = rte_memzone_reserve_aligned(mz_name,
                                     txq->nb_desc * sizeof(struct compas_sg_desc),
                                     socket_id,
                                     RTE_MEMZONE_IOVA_CONTIG,
                                     RTE_CACHE_LINE_SIZE);
    if (!mz) {
        rte_free(txq);
        return -ENOMEM;
    }
    
    txq->desc_ring = (struct compas_sg_desc *)mz->addr;
    txq->desc_ring_iova = mz->iova;
    memset(txq->desc_ring, 0, txq->nb_desc * sizeof(struct compas_sg_desc));
    
    /* Link descriptors */
    for (i = 0; i < txq->nb_desc - 1; i++) {
        next_desc_iova = txq->desc_ring_iova + (i + 1) * sizeof(struct compas_sg_desc);
        txq->desc_ring[i].nxtdesc = COMPAS_ADDR_LO(next_desc_iova);
        txq->desc_ring[i].nxtdesc_msb = COMPAS_ADDR_HI(next_desc_iova);
    }
    txq->desc_ring[i].nxtdesc = COMPAS_ADDR_LO(txq->desc_ring_iova);
    txq->desc_ring[i].nxtdesc_msb = COMPAS_ADDR_HI(txq->desc_ring_iova);
    
    txq->sw_ring = rte_zmalloc_socket("compas_tx_sw_ring",
                                      txq->nb_desc * sizeof(struct rte_mbuf *),
                                      RTE_CACHE_LINE_SIZE, socket_id);
    if (!txq->sw_ring) {
        rte_memzone_free(mz);
        rte_free(txq);
        return -ENOMEM;
    }
    
    txq->head = 0;
    txq->tail = 0;
    
    adapter->tx_queues[queue_id] = txq;
    dev->data->tx_queues[queue_id] = txq;
    
    PMD_LOG(INFO, "TX queue %u setup: %u descriptors at IOVA 0x%lx",
            queue_id, txq->nb_desc, txq->desc_ring_iova);
    
    return 0;
}

static void
compas_tx_queue_release(struct rte_eth_dev *dev, uint16_t qid)
{
    struct compas_tx_queue *txq = dev->data->tx_queues[qid];
    uint16_t i;
    
    if (!txq)
        return;
    
    for (i = 0; i < txq->nb_desc; i++) {
        if (txq->sw_ring[i]) {
            rte_pktmbuf_free(txq->sw_ring[i]);
            txq->sw_ring[i] = NULL;
        }
    }
    
    rte_free(txq->sw_ring);
    rte_free(txq);
}

/* ========== RX Burst (Fast Path) ========== */

static uint16_t
compas_recv_pkts(void *rx_queue, struct rte_mbuf **rx_pkts, uint16_t nb_pkts)
{
    struct compas_rx_queue *rxq = rx_queue;
    struct compas_sg_desc *desc;
    struct rte_mbuf *mbuf, *new_mbuf;
    uint16_t nb_rx = 0;
    uint16_t head = rxq->head;
    uint32_t status, pkt_len, dmasr;
    rte_iova_t tail_desc_iova;
    uint16_t refill_start;
    uint16_t original_head = head;  /* FIX: Save original position for refill tracking */
    
    /* Check for DMA errors (from kernel nic_rx_irq line 594)
     * RISC-V FIX: Use acquire read so subsequent descriptor reads see
     * effects of any DMA completion signaled by hardware. */
    dmasr = compas_read32_acquire(rxq->mmio_base, COMPAS_S2MM_DMASR);
    if (unlikely(dmasr & COMPAS_DMASR_ERIRQ)) {
        PMD_LOG(ERR, "RX DMA error detected: DMASR=0x%x", dmasr);
        /* Clear error bits by writing 1 - use ordered write */
        compas_write32_ordered(rxq->mmio_base, COMPAS_S2MM_DMASR, dmasr);
    }
    
    /* RISC-V: The acquire read above already provides ordering.
     * This additional barrier is for completeness and x86 compatibility. */
    rte_rmb();
    
    /* Poll completed descriptors (from kernel nic_rx_iocirq) */
    while (nb_rx < nb_pkts && head != rxq->tail) {
        desc = &rxq->desc_ring[head];
        status = desc->status;
        
        /* Check completion bit */
        if (!(status & COMPAS_DESC_STATUS_CMPLT))
            break;
        
        /* Check SOF/EOF (single-fragment only for now) */
        if (!(status & COMPAS_DESC_STATUS_RXSOF) ||
            !(status & COMPAS_DESC_STATUS_RXEOF)) {
            PMD_LOG(WARNING, "Multi-fragment RX not supported, dropping");
            desc->status = 0;
            head = (head + 1) % rxq->nb_desc;
            continue;
        }
        
        pkt_len = status & 0x3FFFFFF;  /* bits [25:0] */
        mbuf = rxq->sw_ring[head];
        
        if (unlikely(!mbuf)) {
            desc->status = 0;
            head = (head + 1) % rxq->nb_desc;
            continue;
        }
        
        /* Set mbuf metadata */
        mbuf->data_len = pkt_len;
        mbuf->pkt_len = pkt_len;
        mbuf->port = rxq->port_id;
        
        rx_pkts[nb_rx++] = mbuf;
        rxq->sw_ring[head] = NULL;
        
        /* Clear descriptor for refill */
        desc->status = 0;
        desc->buff_addr = 0;
        desc->buff_addr_msb = 0;
        
        rxq->rx_pkts++;
        rxq->rx_bytes += pkt_len;
        
        head = (head + 1) % rxq->nb_desc;
    }
    
    rxq->head = head;
    
    /* Refill RX ring with new mbufs (from kernel nic_rx_alloc/map) */
    /* FIX: Track refill progress separately from head */
    refill_start = original_head;
    while (refill_start != head) {
        desc = &rxq->desc_ring[refill_start];
        
        new_mbuf = rte_pktmbuf_alloc(rxq->mb_pool);
        if (unlikely(!new_mbuf)) {
            PMD_LOG(ERR, "Failed to allocate RX mbuf");
            break;
        }
        
        rxq->sw_ring[refill_start] = new_mbuf;
        
        /* Map buffer into descriptor */
        desc->buff_addr = COMPAS_ADDR_LO(rte_mbuf_data_iova(new_mbuf));
        desc->buff_addr_msb = COMPAS_ADDR_HI(rte_mbuf_data_iova(new_mbuf));
        desc->ctrl = COMPAS_RX_BUF_SIZE;  /* buff_len in lower 26 bits */
        
        refill_start = (refill_start + 1) % rxq->nb_desc;
    }
    
    /* Update tail pointer (doorbell) to last refilled descriptor (from kernel line 559) */
    /* FIX: Ring doorbell if we refilled anything (refill_start moved from original_head) */
    /* FIX: Use refill_start for tail calculation (not head) in case allocation failed */
    if (refill_start != original_head) {
        /* Set tail to last successfully refilled descriptor */
        rxq->tail = (refill_start == 0) ? (rxq->nb_desc - 1) : (refill_start - 1);
        tail_desc_iova = rxq->desc_ring_iova + 
                         rxq->tail * sizeof(struct compas_sg_desc);
        
        /* RISC-V FIX: Use proper doorbell function with release semantics.
         * This ensures all descriptor writes are globally visible before
         * the hardware sees the new tail pointer.
         * 
         * Old code used rte_wmb() which maps to "fence w,w" on RISC-V.
         * This only orders memory-to-memory, NOT memory-to-I/O!
         * We need "fence w,o" (write → output) for device I/O.
         */
        compas_doorbell64(rxq->mmio_base,
                          COMPAS_S2MM_TAILDESC, COMPAS_S2MM_TAILDESC_MSB,
                          tail_desc_iova);
    }
    
    return nb_rx;
}

/* ========== TX Burst (Fast Path) ========== */

static uint16_t
compas_xmit_pkts(void *tx_queue, struct rte_mbuf **tx_pkts, uint16_t nb_pkts)
{
    struct compas_tx_queue *txq = tx_queue;
    struct compas_sg_desc *desc;
    struct rte_mbuf *mbuf;
    uint16_t nb_tx = 0;
    uint16_t head = txq->head;
    uint16_t tail = txq->tail;
    uint16_t free_desc;
    uint32_t dmasr;
    rte_iova_t pkt_iova, tail_desc_iova;
    
    /* Check for DMA errors (from kernel nic_tx_irq line 332)
     * RISC-V FIX: Use acquire read so subsequent descriptor reads see
     * effects of any DMA completion signaled by hardware. */
    dmasr = compas_read32_acquire(txq->mmio_base, COMPAS_MM2S_DMASR);
    if (unlikely(dmasr & COMPAS_DMASR_ERIRQ)) {
        PMD_LOG(ERR, "TX DMA error detected: DMASR=0x%x", dmasr);
        /* Clear error bits by writing 1 - use ordered write */
        compas_write32_ordered(txq->mmio_base, COMPAS_MM2S_DMASR, dmasr);
    }
    
    /* Reclaim completed TX descriptors (from kernel nic_tx_iocirq) 
     * RISC-V: The acquire read above already provides ordering. */
    rte_rmb();
    while (tail != head) {
        desc = &txq->desc_ring[tail];
        if (!(desc->status & COMPAS_DESC_STATUS_CMPLT))
            break;
        
        mbuf = txq->sw_ring[tail];
        if (mbuf) {
            txq->tx_pkts++;
            txq->tx_bytes += mbuf->pkt_len;
            rte_pktmbuf_free(mbuf);
            txq->sw_ring[tail] = NULL;
        }
        
        desc->status = 0;
        desc->buff_addr = 0;
        desc->buff_addr_msb = 0;
        
        tail = (tail + 1) % txq->nb_desc;
    }
    txq->tail = tail;
    
    /* Calculate free descriptors */
    if (head >= tail)
        free_desc = txq->nb_desc - (head - tail) - 1;
    else
        free_desc = tail - head - 1;
    
    if (free_desc < nb_pkts)
        nb_pkts = free_desc;
    
    /* Enqueue new packets (from kernel nic_start_xmit) */
    for (nb_tx = 0; nb_tx < nb_pkts; nb_tx++) {
        mbuf = tx_pkts[nb_tx];
        desc = &txq->desc_ring[head];
        
        /* Single-segment only for now */
        if (unlikely(mbuf->nb_segs > 1)) {
            PMD_LOG(WARNING, "Multi-segment TX not supported");
            break;
        }
        
        /* FIX: Validate packet length fits in 26-bit field (max ~67MB) */
        if (unlikely(mbuf->data_len > 0x3FFFFFF)) {
            PMD_LOG(ERR, "Packet too large: %u bytes (max %u)",
                    mbuf->data_len, 0x3FFFFFF);
            break;
        }
        
        pkt_iova = rte_mbuf_data_iova(mbuf);
        
        desc->buff_addr = COMPAS_ADDR_LO(pkt_iova);
        desc->buff_addr_msb = COMPAS_ADDR_HI(pkt_iova);
        desc->ctrl = mbuf->data_len | COMPAS_DESC_CTRL_TXSOF | COMPAS_DESC_CTRL_TXEOF;
        desc->status = 0;
        
        txq->sw_ring[head] = mbuf;
        head = (head + 1) % txq->nb_desc;
    }
    
    if (nb_tx > 0) {
        txq->head = head;
        
        /* Ring doorbell: write tail descriptor address (from kernel line 838) */
        tail_desc_iova = txq->desc_ring_iova +
                         ((head == 0) ? (txq->nb_desc - 1) : (head - 1)) *
                         sizeof(struct compas_sg_desc);
        
        /* RISC-V FIX: Use proper doorbell function with release semantics.
         * This ensures:
         * 1. All descriptor memory writes are globally visible
         * 2. The TAILDESC_LO write completes before TAILDESC_MSB
         * 3. Hardware reads consistent 64-bit address
         * 
         * Critical for AXI DMA which reads TAILDESC to determine work range.
         */
        compas_doorbell64(txq->mmio_base,
                          COMPAS_MM2S_TAILDESC, COMPAS_MM2S_TAILDESC_MSB,
                          tail_desc_iova);
    }
    
    return nb_tx;
}

/* ========== Device Lifecycle Ops ========== */

static int
compas_dev_configure(struct rte_eth_dev *dev __rte_unused)
{
    return 0;
}

static int
compas_dev_start(struct rte_eth_dev *dev)
{
    struct compas_adapter *adapter = dev->data->dev_private;
    struct compas_rx_queue *rxq;
    struct compas_tx_queue *txq;
    uint16_t i;
    rte_iova_t desc_iova;
    
    /* Initialize RX queues (from kernel nic_open) */
    for (i = 0; i < dev->data->nb_rx_queues; i++) {
        rxq = adapter->rx_queues[i];
        
        /* Pre-allocate RX mbufs */
        for (uint16_t j = 0; j < rxq->nb_desc; j++) {
            struct rte_mbuf *mbuf = rte_pktmbuf_alloc(rxq->mb_pool);
            if (!mbuf) {
                PMD_LOG(ERR, "Failed to pre-allocate RX mbufs");
                return -ENOMEM;
            }
            
            rxq->sw_ring[j] = mbuf;
            rxq->desc_ring[j].buff_addr = COMPAS_ADDR_LO(rte_mbuf_data_iova(mbuf));
            rxq->desc_ring[j].buff_addr_msb = COMPAS_ADDR_HI(rte_mbuf_data_iova(mbuf));
            rxq->desc_ring[j].ctrl = COMPAS_RX_BUF_SIZE;
        }
        
        /* RISC-V FIX: Use proper I/O barrier before writing to hardware registers.
         * rte_wmb() maps to "fence w,w" which only orders memory-to-memory.
         * We need "fence w,o" to order memory writes before I/O writes.
         * (from kernel init_regs line 183: dma_wmb()) */
        compas_io_wmb();
        
        /* Program RX ring base address (from kernel init_regs line 199) 
         * RISC-V FIX: Use ordered 64-bit write for CURDESC */
        compas_write64_ordered(adapter->mmio_base,
                               COMPAS_S2MM_CURDESC, COMPAS_S2MM_CURDESC_MSB,
                               rxq->desc_ring_iova);
        
        /* Fence between CURDESC and TAILDESC writes */
        compas_io_fence();
        
        /* Set tail to last descriptor - use doorbell function for TAILDESC */
        rxq->tail = rxq->nb_desc - 1;
        desc_iova = rxq->desc_ring_iova + rxq->tail * sizeof(struct compas_sg_desc);
        compas_write64_ordered(adapter->mmio_base,
                               COMPAS_S2MM_TAILDESC, COMPAS_S2MM_TAILDESC_MSB,
                               desc_iova);
        
        dev->data->rx_queue_state[i] = RTE_ETH_QUEUE_STATE_STARTED;
    }
    
    /* Initialize TX queues */
    for (i = 0; i < dev->data->nb_tx_queues; i++) {
        txq = adapter->tx_queues[i];
        
        /* RISC-V FIX: This section had NO memory barriers!
         * On RISC-V, all four writes could be reordered arbitrarily.
         * The DMA engine expects CURDESC to be set before TAILDESC.
         * 
         * Program TX ring base address (from kernel init_regs line 195) */
        compas_write64_ordered(adapter->mmio_base,
                               COMPAS_MM2S_CURDESC, COMPAS_MM2S_CURDESC_MSB,
                               txq->desc_ring_iova);
        
        /* Fence between CURDESC and TAILDESC */
        compas_io_fence();
        
        /* For TX, TAILDESC = CURDESC initially (no pending work) */
        compas_write64_ordered(adapter->mmio_base,
                               COMPAS_MM2S_TAILDESC, COMPAS_MM2S_TAILDESC_MSB,
                               txq->desc_ring_iova);
        
        dev->data->tx_queue_state[i] = RTE_ETH_QUEUE_STATE_STARTED;
    }
    
    /* Start DMA engines */
    if (compas_hw_start(adapter) < 0)
        return -EIO;
    
    dev->data->dev_link.link_status = RTE_ETH_LINK_UP;
    
    PMD_LOG(INFO, "Device started");
    return 0;
}

static int
compas_dev_stop(struct rte_eth_dev *dev)
{
    struct compas_adapter *adapter = dev->data->dev_private;
    uint16_t i;
    
    compas_hw_stop(adapter);
    
    dev->data->dev_link.link_status = RTE_ETH_LINK_DOWN;
    
    for (i = 0; i < dev->data->nb_rx_queues; i++)
        dev->data->rx_queue_state[i] = RTE_ETH_QUEUE_STATE_STOPPED;
    for (i = 0; i < dev->data->nb_tx_queues; i++)
        dev->data->tx_queue_state[i] = RTE_ETH_QUEUE_STATE_STOPPED;
    
    PMD_LOG(INFO, "Device stopped");
    return 0;
}

static int
compas_dev_close(struct rte_eth_dev *dev)
{
    PMD_LOG(INFO, "Closing device");
    
    if (rte_eal_process_type() != RTE_PROC_PRIMARY)
        return 0;
    
    dev->data->mac_addrs = NULL;
    return 0;
}

static int
compas_dev_info_get(struct rte_eth_dev *dev __rte_unused,
                    struct rte_eth_dev_info *dev_info)
{
    dev_info->max_rx_queues = COMPAS_MAX_RX_QUEUES;
    dev_info->max_tx_queues = COMPAS_MAX_TX_QUEUES;
    dev_info->min_rx_bufsize = 64;
    dev_info->max_rx_pktlen = COMPAS_RX_BUF_SIZE;
    dev_info->max_mac_addrs = 1;
    
    return 0;
}

static int
compas_stats_get(struct rte_eth_dev *dev, struct rte_eth_stats *stats)
{
    struct compas_adapter *adapter = dev->data->dev_private;
    uint16_t i;
    
    /* FIX: Add NULL checks to prevent crashes if queue not set up */
    for (i = 0; i < dev->data->nb_rx_queues; i++) {
        struct compas_rx_queue *rxq = adapter->rx_queues[i];
        if (rxq) {
            stats->ipackets += rxq->rx_pkts;
            stats->ibytes += rxq->rx_bytes;
        }
    }
    
    for (i = 0; i < dev->data->nb_tx_queues; i++) {
        struct compas_tx_queue *txq = adapter->tx_queues[i];
        if (txq) {
            stats->opackets += txq->tx_pkts;
            stats->obytes += txq->tx_bytes;
        }
    }
    
    return 0;
}

static int
compas_stats_reset(struct rte_eth_dev *dev)
{
    struct compas_adapter *adapter = dev->data->dev_private;
    uint16_t i;
    
    for (i = 0; i < COMPAS_MAX_RX_QUEUES; i++) {
        if (adapter->rx_queues[i]) {
            adapter->rx_queues[i]->rx_pkts = 0;
            adapter->rx_queues[i]->rx_bytes = 0;
        }
    }
    
    for (i = 0; i < COMPAS_MAX_TX_QUEUES; i++) {
        if (adapter->tx_queues[i]) {
            adapter->tx_queues[i]->tx_pkts = 0;
            adapter->tx_queues[i]->tx_bytes = 0;
        }
    }
    
    return 0;
}

static int
compas_link_update(struct rte_eth_dev *dev __rte_unused,
                   int wait_to_complete __rte_unused)
{
    /* Platform device - link always up when device is started */
    return 0;
}

/* ========== eth_dev_ops Structure ========== */

static const struct eth_dev_ops compas_eth_dev_ops = {
    .dev_configure        = compas_dev_configure,
    .dev_start            = compas_dev_start,
    .dev_stop             = compas_dev_stop,
    .dev_close            = compas_dev_close,
    .dev_infos_get        = compas_dev_info_get,
    .rx_queue_setup       = compas_rx_queue_setup,
    .tx_queue_setup       = compas_tx_queue_setup,
    .rx_queue_release     = compas_rx_queue_release,
    .tx_queue_release     = compas_tx_queue_release,
    .link_update          = compas_link_update,
    .stats_get            = compas_stats_get,
    .stats_reset          = compas_stats_reset,
};

/* ========== vfio-platform Device Probe ========== */

#define COMPAS_VFIO_PATH_ARG    "vfio_path"
#define COMPAS_MMIO_ADDR_ARG    "mmio_addr"
#define COMPAS_MMIO_SIZE_ARG    "mmio_size"

/* FIX: Custom kvargs callback for parsing string arguments */
static int
parse_string_arg(const char *key __rte_unused, const char *value, void *extra_args)
{
    if (!value || !extra_args)
        return -EINVAL;
    *(const char **)extra_args = value;
    return 0;
}

/* FIX: Custom kvargs callback for parsing uint64 arguments */
static int
parse_uint64_arg(const char *key __rte_unused, const char *value, void *extra_args)
{
    char *endptr;
    uint64_t val;
    
    if (!value || !extra_args)
        return -EINVAL;
    
    val = strtoull(value, &endptr, 0);
    if (*endptr != '\0')
        return -EINVAL;
    
    *(uint64_t *)extra_args = val;
    return 0;
}

static int
compas_dev_create(struct rte_vdev_device *vdev,
                  const char *vfio_path,
                  uint64_t mmio_addr,
                  size_t mmio_size)
{
    struct rte_eth_dev *eth_dev;
    struct compas_adapter *adapter;
    int fd;
    void *mmio_base;
    
    PMD_LOG(INFO, "Creating COMPAS device: vfio=%s, mmio=0x%lx, size=0x%zx",
            vfio_path ? vfio_path : "none", mmio_addr, mmio_size);
    
    /* For vfio-platform, you would open /dev/vfio/<group> and use ioctl */
    /* For now, use direct mmap (requires /dev/mem access or UIO) */
    if (vfio_path) {
        PMD_LOG(ERR, "vfio-platform support not yet implemented");
        PMD_LOG(ERR, "Use UIO or pass mmio_addr for /dev/mem mapping");
        return -ENOTSUP;
    }
    
    /* Direct MMIO mapping (fallback for testing) */
    fd = open("/dev/mem", O_RDWR | O_SYNC);
    if (fd < 0) {
        PMD_LOG(ERR, "Failed to open /dev/mem: %s", strerror(errno));
        return -errno;
    }
    
    mmio_base = mmap(NULL, mmio_size, PROT_READ | PROT_WRITE,
                     MAP_SHARED, fd, mmio_addr);
    close(fd);
    
    if (mmio_base == MAP_FAILED) {
        PMD_LOG(ERR, "Failed to mmap MMIO region: %s", strerror(errno));
        return -errno;
    }
    
    /* Allocate eth_dev */
    eth_dev = rte_eth_vdev_allocate(vdev, sizeof(struct compas_adapter));
    if (!eth_dev) {
        munmap(mmio_base, mmio_size);
        return -ENOMEM;
    }
    
    adapter = eth_dev->data->dev_private;
    adapter->mmio_base = mmio_base;
    adapter->mmio_size = mmio_size;
    adapter->vfio_fd = -1;
    
    /* Generate random MAC */
    rte_eth_random_addr(adapter->mac_addr.addr_bytes);
    adapter->mac_addr.addr_bytes[0] = 0x02;  /* locally administered */
    
    eth_dev->data->mac_addrs = &adapter->mac_addr;
    eth_dev->data->nb_rx_queues = 0;
    eth_dev->data->nb_tx_queues = 0;
    eth_dev->data->dev_link.link_speed = RTE_ETH_SPEED_NUM_10G;
    eth_dev->data->dev_link.link_duplex = RTE_ETH_LINK_FULL_DUPLEX;
    eth_dev->data->dev_link.link_status = RTE_ETH_LINK_DOWN;
    eth_dev->data->dev_link.link_autoneg = RTE_ETH_LINK_FIXED;
    
    eth_dev->dev_ops = &compas_eth_dev_ops;
    eth_dev->rx_pkt_burst = compas_recv_pkts;
    eth_dev->tx_pkt_burst = compas_xmit_pkts;
    
    /* Reset hardware */
    compas_hw_reset(adapter);
    
    rte_eth_dev_probing_finish(eth_dev);
    
    PMD_LOG(INFO, "COMPAS device created successfully");
    return 0;
}

static int
compas_probe(struct rte_vdev_device *vdev)
{
    struct rte_kvargs *kvlist;
    const char *name, *params;
    const char *vfio_path = NULL;
    uint64_t mmio_addr = 0x40010000;  /* Default from kernel driver */
    uint64_t mmio_size = 0x10000;
    int ret;
    
    name = rte_vdev_device_name(vdev);
    params = rte_vdev_device_args(vdev);
    
    PMD_LOG(INFO, "Probing COMPAS PMD: %s", name);
    
    if (params) {
        kvlist = rte_kvargs_parse(params, NULL);
        if (!kvlist)
            return -EINVAL;
        
        /* FIX: Use custom parse callbacks instead of non-existent DPDK functions */
        if (rte_kvargs_count(kvlist, COMPAS_VFIO_PATH_ARG) == 1) {
            if (rte_kvargs_process(kvlist, COMPAS_VFIO_PATH_ARG,
                                   parse_string_arg, &vfio_path) < 0) {
                PMD_LOG(ERR, "Failed to parse %s argument", COMPAS_VFIO_PATH_ARG);
                rte_kvargs_free(kvlist);
                return -EINVAL;
            }
        }
        
        if (rte_kvargs_count(kvlist, COMPAS_MMIO_ADDR_ARG) == 1) {
            if (rte_kvargs_process(kvlist, COMPAS_MMIO_ADDR_ARG,
                                   parse_uint64_arg, &mmio_addr) < 0) {
                PMD_LOG(ERR, "Failed to parse %s argument", COMPAS_MMIO_ADDR_ARG);
                rte_kvargs_free(kvlist);
                return -EINVAL;
            }
        }
        
        if (rte_kvargs_count(kvlist, COMPAS_MMIO_SIZE_ARG) == 1) {
            if (rte_kvargs_process(kvlist, COMPAS_MMIO_SIZE_ARG,
                                   parse_uint64_arg, &mmio_size) < 0) {
                PMD_LOG(ERR, "Failed to parse %s argument", COMPAS_MMIO_SIZE_ARG);
                rte_kvargs_free(kvlist);
                return -EINVAL;
            }
        }
        
        rte_kvargs_free(kvlist);
    }
    
    ret = compas_dev_create(vdev, vfio_path, mmio_addr, mmio_size);
    return ret;
}

static int
compas_remove(struct rte_vdev_device *vdev)
{
    struct rte_eth_dev *eth_dev;
    struct compas_adapter *adapter;
    
    eth_dev = rte_eth_dev_allocated(rte_vdev_device_name(vdev));
    if (!eth_dev)
        return 0;
    
    adapter = eth_dev->data->dev_private;
    
    if (adapter->mmio_base)
        munmap((void *)adapter->mmio_base, adapter->mmio_size);
    
    compas_dev_close(eth_dev);
    rte_eth_dev_release_port(eth_dev);
    
    PMD_LOG(INFO, "COMPAS device removed");
    return 0;
}

static struct rte_vdev_driver compas_drv = {
    .probe = compas_probe,
    .remove = compas_remove,
};

RTE_PMD_REGISTER_VDEV(net_compas, compas_drv);
RTE_PMD_REGISTER_PARAM_STRING(net_compas,
    COMPAS_VFIO_PATH_ARG "=<string> "
    COMPAS_MMIO_ADDR_ARG "=<uint64> "
    COMPAS_MMIO_SIZE_ARG "=<uint64>");
