# User-space programs of Lab 8 (the kernel module is built in button_driver/)
CC       ?= gcc
CXX      ?= g++
CFLAGS   := -Wall -Wextra -O2

# JetPack 4.3+ ships OpenCV 4 (opencv4.pc), older releases ship opencv.pc
OPENCV   := $(shell pkg-config --exists opencv4 && echo opencv4 || echo opencv)
GST_LIBS := $(shell pkg-config --cflags --libs gstreamer-1.0 gstreamer-app-1.0 gstreamer-video-1.0 $(OPENCV))

.PHONY: all clean drivers
all: item1 item2 item3

item1: item1.c lab8_led.h
	$(CC) $(CFLAGS) -o $@ $< -lpthread

item2: item2.c lab8_led.h
	$(CC) $(CFLAGS) -o $@ $< -lpthread

# item3 uses OpenCV (C++ API), so it is compiled by the C++ front end of gcc
item3: item3.cpp lab8_led.h button_driver/button_event.h
	$(CXX) $(CFLAGS) -std=c++11 -o $@ $< $(GST_LIBS) -lpthread

drivers:
	$(MAKE) -C led_driver
	$(MAKE) -C adc_driver
	$(MAKE) -C button_driver

clean:
	rm -f item1 item2 item3
	$(MAKE) -C led_driver clean
	$(MAKE) -C adc_driver clean
	$(MAKE) -C button_driver clean
