obj-m += uvm_sim_kmd.o
ccflags-y := -I$(src)/../include -Wall -Wextra

all:
	$(MAKE) -C /lib/modules/$(shell uname -r)/build M=$(PWD) modules

clean:
	$(MAKE) -C /lib/modules/$(shell uname -r)/build M=$(PWD) clean

