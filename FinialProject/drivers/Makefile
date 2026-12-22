obj-m += smart_home_drv.o

KDIR ?= /lib/modules/$(shell uname -r)/build
PWD  := $(shell pwd)

all:
	$(MAKE) -C $(KDIR) M=$(PWD) modules
	$(MAKE) -C adc_driver

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean
	$(MAKE) -C adc_driver clean
