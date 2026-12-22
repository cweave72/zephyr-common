# Make settings for pluto_cpu1. common.mk includes this file for this board.
#
# Linux on the Pluto loads and starts the Zephyr ELF through remoteproc.
# There is no west runner. Use these targets:
#
#   make deploy   copy build/zephyr/zephyr.elf to the Pluto and restart CPU1
#   make reset    restart CPU1 with the ELF that is on the Pluto
#
# PLUTO_HOST is the ssh host name of the Pluto (ssh config entry or address).

PLUTO_HOST ?= pluto
PLUTO_FW ?= zephyr.elf
PLUTO_RPROC := /sys/class/remoteproc/remoteproc0

# Stop CPU1 if it runs, select the firmware, start CPU1, show the state.
PLUTO_RESTART := \
    s=$$(cat $(PLUTO_RPROC)/state); \
    [ "$$s" = running ] && echo stop > $(PLUTO_RPROC)/state; \
    echo $(PLUTO_FW) > $(PLUTO_RPROC)/firmware && \
    echo start > $(PLUTO_RPROC)/state && \
    echo "remoteproc0: $$(cat $(PLUTO_RPROC)/state)"

RESET_CMD = ssh $(PLUTO_HOST) '$(PLUTO_RESTART)'

.PHONY: deploy
deploy:
	scp build/zephyr/zephyr.elf $(PLUTO_HOST):/lib/firmware/$(PLUTO_FW)
	ssh $(PLUTO_HOST) '$(PLUTO_RESTART)'
