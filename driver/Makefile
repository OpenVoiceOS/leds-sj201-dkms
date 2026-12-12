KDIR ?= /lib/modules/$(shell uname -r)/build

all: modules sj201-leds.dtbo sj201-rev6.dtbo sj201-rev10.dtbo

modules: leds-sj201.c snd-soc-sj201.c Kbuild
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules

sj201-leds.dtbo: sj201-leds-overlay.dts
	dtc -@ -I dts -O dtb -W no-unit_address_vs_reg -W no-reg_format -W no-avoid_default_addr_size -o $@ $<

sj201-rev6.dtbo: sj201-rev6-overlay.dts
	dtc -@ -I dts -O dtb -W no-unit_address_vs_reg -W no-reg_format -W no-avoid_default_addr_size -o $@ $<

sj201-rev10.dtbo: sj201-rev10-overlay.dts
	dtc -@ -I dts -O dtb -W no-unit_address_vs_reg -W no-reg_format -W no-avoid_default_addr_size -o $@ $<

clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
	rm -f sj201-leds.dtbo sj201-rev6.dtbo sj201-rev10.dtbo

.PHONY: all modules clean
