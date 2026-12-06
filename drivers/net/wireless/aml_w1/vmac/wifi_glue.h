/*
 * Prototypes shared between the translation units of the W1 Wi-Fi driver.
 */
#ifndef _WIFI_GLUE_H_
#define _WIFI_GLUE_H_

#include <linux/types.h>

/* SDIO bus glue (w1_sdio.c) */
int w1_aml_w1_sdio_init(void);
void w1_aml_w1_sdio_exit(void);
void w1_set_wifi_bt_sdio_driver_bit(bool is_register, int shift);

/* Device tree glue (wifi_dt.c) */
int wifi_dt_register(void);
void wifi_dt_unregister(void);
int wifi_irq_num(void);
int wifi_irq_trigger_level(void);

/* Register access helpers (wifi_drv_reg_ops.c) */
unsigned int rf_read_register(unsigned int addr);
void rf_write_register(unsigned int addr, unsigned int data);
unsigned int fi_ahb_read(unsigned int addr);
void fi_ahb_write(unsigned int addr, unsigned int data);

#endif /* _WIFI_GLUE_H_ */
