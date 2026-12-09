# SPDX-License-Identifier: GPL-2.0
# Amlogic W1 Wi-Fi: aml_sdio (transport) + vlsicomm (fullmac driver)

obj-$(CONFIG_AML_W1) += aml_sdio.o vlsicomm.o

aml_sdio-y := w1_sdio/w1_sdio.o wifi_dt.o

# $(src) is relative to the external module root for M= builds and may be
# relative to the kernel source directory for in-tree submake invocations.
w1-vmac-dir := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))

vlsicomm-srcs := $(wildcard $(w1-vmac-dir)/*.c $(w1-vmac-dir)/crypto/*.c)
vlsicomm-objs-all := $(patsubst $(w1-vmac-dir)/%.c,%.o,$(vlsicomm-srcs))
# Kbuild generates <module>.mod.c in the source directory for in-tree module
# builds. Do not collect those generated sources into the other module: their
# __this_module definitions otherwise cause duplicate-symbol errors with LLD.
vlsicomm-y := $(filter-out wifi_dt.o %.mod.o,$(vlsicomm-objs-all))

ccflags-y += -I$(w1-vmac-dir) -I$(w1-vmac-dir)/local_include -I$(w1-vmac-dir)/../common
ccflags-y += -DSYSTEM64 -DPROJECT_W1 -DRF_T9026 -DUSE_T902X_RF -DWITH_RF
ccflags-y += -DCONFIG_SDIO_IF -DFPGA -DSDIO_BUILD_IN -DHAL_FPGA_VER
ccflags-y += -DCONFIG_AML_CFG80211 -DCONFIG_P2P -DCONFIG_WFD -DCONFIG_WAPI
ccflags-y += -DCONFIG_MAC_SUPPORT -DCONFIG_CONCURRENT_MODE -DCONFIG_AML_USE_STATIC_BUF
ccflags-y += -DCONFIG_GXL -DCONFIG_HAS_WAKELOCK
ccflags-y += -DPHY_TEST_FUNC -DINTER_BEACON -DSRAM_CONCURRENT -DCTS_VERIFIER_GAS
ccflags-y += -DFW_RF_CALIBRATION -DAML_WPA3 -DDYNAMIC_BW -DWIFI_CAPTURE
ccflags-y += -DUSE_GPIO_IRQ=1 -DUSE_SDIO_IRQ=0
ccflags-y += -DWIFIMAC_PATH=\"/storage/.config/wifimac.txt\"
ccflags-y += -Wframe-larger-than=200000000 -Wlarger-than=20000000
ccflags-y += -Wno-enum-conversion -Wno-strict-prototypes -Wno-implicit-function-declaration
ccflags-y += -Wno-int-conversion -Wno-misleading-indentation -Wno-unused-but-set-variable
ccflags-y += -Wno-extra-tokens -Wno-unused-label -Wno-macro-redefined
ccflags-y += -Wno-unused-function -Wno-unused-variable -Wno-format
