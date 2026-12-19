/* RTL8821CE PCIe DMA transport; requires prior device power/MAC/PHY setup. */
#ifndef RTL8821CE_DMA_H
#define RTL8821CE_DMA_H
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
#define RTL8821CE_RING 16
#define RTL8821CE_RX_BYTES 11478
#define RTL8821CE_TX_BYTES 2048
struct rtl8821ce_io {
    void *arg;
    uint8_t (*r8)(void *,unsigned);
    uint16_t (*r16)(void *,unsigned);
    uint32_t (*r32)(void *,unsigned);
    void (*w8)(void *,unsigned,uint8_t);
    void (*w16)(void *,unsigned,uint16_t);
    void (*w32)(void *,unsigned,uint32_t);
    /* Returns aligned, zeroable, coherent memory plus a 32-bit bus address.
       Bus address must cover the entire allocation, not just its first byte. */
    void *(*alloc)(void *,size_t,unsigned,uint32_t *);
    void (*barrier)(void *); /* DMA write/read memory ordering */
    void (*delay_us)(void *,unsigned);
};
struct rtl8821ce_bd {uint16_t size, pages;uint32_t bus;};
struct rtl8821ce_queue {
    struct rtl8821ce_bd *bd;
    uint8_t *buf;
    uint32_t bd_bus,buf_bus;
    unsigned wp;
};
struct rtl8821ce_dma {
    struct rtl8821ce_io io;
    struct rtl8821ce_queue tx[8];
    struct rtl8821ce_bd *rx;
    uint8_t *rxbuf;
    uint32_t rx_bus,rxbuf_bus;
    unsigned rp,tag,programmed,rf_ready,channel,macid,rx_has_fcs;
    unsigned bad_rx,tag_errors;
};
/* Allocation does not write any hardware register. Program only after
 * platform ownership, MMIO, bus mastering, power and DMA quiesce verified. */
int rtl8821ce_dma_allocate(struct rtl8821ce_dma *,const struct rtl8821ce_io *);
int rtl8821ce_dma_program(struct rtl8821ce_dma *);
void rtl8821ce_dma_disable_tx(struct rtl8821ce_dma *);
/* Called by board-specific RF init AFTER calibration, firmware/media and
 * channel/regulatory configuration. Does not configure PHY itself. */
int rtl8821ce_dma_start_frames(struct rtl8821ce_dma *,unsigned channel,unsigned macid,unsigned rx_has_fcs);
int rtl8821ce_dma_tx(struct rtl8821ce_dma *,const uint8_t *,size_t);
unsigned rtl8821ce_dma_poll(struct rtl8821ce_dma *,unsigned budget,void (*rx)(void *,const uint8_t *,size_t),void *);
struct rtl8821ce_fw_section {uint32_t address;size_t offset,length;};
int rtl8821ce_fw_layout(const uint8_t *,size_t,struct rtl8821ce_fw_section out[3]);
/* Pass the bundled, provenance-verified 8821C firmware; this routine validates layout, not authenticity. Caller must
 * perform chip power-up and PCIe PHY/link setup, then rebuild
 * descriptor rings, MAC/baseband/RF and verify firmware H2C/C2H. No RF TX. */
int rtl8821ce_fw_download(struct rtl8821ce_dma *,const uint8_t *,size_t,unsigned reserved_page);
/* Board efuse decode/read: 512 physical bytes, 96 protected tail, 512
 * logical bytes. The read function never programs or burns eFuse. */
struct rtl8821ce_board_info {
    uint8_t mac[6], rfe, channel_plan, country[2], xtal, thermal;
    uint8_t logical[512]; /* preserve board-specific TX power table */
};
int rtl8821ce_efuse_decode(const uint8_t physical[512],struct rtl8821ce_board_info *);
int rtl8821ce_efuse_read(const struct rtl8821ce_io *,struct rtl8821ce_board_info *);
/* PCIe-specific chip power state machine. Caller owns PCI function, has
 * initialized PCIe PHY/link and quiesced DMA. No BB/RF enable or TX. */
int rtl8821ce_power_on_pre_rf(const struct rtl8821ce_io *);
int rtl8821ce_power_off(const struct rtl8821ce_io *);
#ifdef __cplusplus
}
#endif
#endif
