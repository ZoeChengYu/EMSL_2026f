CXX      ?= g++
CXXFLAGS := -Wall -Wextra -O2 -std=c++11

OPENCV   := $(shell pkg-config --exists opencv4 && echo opencv4 || echo opencv)
PKG_CFGS := $(shell pkg-config --cflags gstreamer-1.0 gstreamer-app-1.0 gstreamer-video-1.0 freetype2 $(OPENCV))
PKG_LIBS := $(shell pkg-config --libs gstreamer-1.0 gstreamer-app-1.0 gstreamer-video-1.0 freetype2 $(OPENCV))

CUDA_DIR ?= /usr/local/cuda
CUDA_INC := -I$(CUDA_DIR)/include
CUDA_LIB := -L$(CUDA_DIR)/lib64 -lcudart -lnvinfer

SRCS     := pose_game.cpp yolo_pose.cpp
HDRS     := yolo_pose.hpp cjk_text.hpp pose_judge.hpp lab9_hw.h button_driver/button_event.h

.PHONY: all clean drivers

all: pose_game

pose_game: $(SRCS) $(HDRS)
	$(CXX) $(CXXFLAGS) $(PKG_CFGS) $(CUDA_INC) -o $@ $(SRCS) $(PKG_LIBS) $(CUDA_LIB) -lpthread

drivers:
	$(MAKE) -C led_driver
	$(MAKE) -C adc_driver
	$(MAKE) -C button_driver

clean:
	rm -f pose_game
	$(MAKE) -C led_driver clean
	$(MAKE) -C adc_driver clean
	$(MAKE) -C button_driver clean
