# SPDX-License-Identifier: GPL-2.0
# Amlogic W1 Bluetooth SDIO channel

obj-$(CONFIG_AML_W1) += sdio_bt.o
sdio_bt-y := bt_hal_plateform.o

ccflags-y += -I$(abspath $(dir $(lastword $(MAKEFILE_LIST))))
