# Lab 8 - Multithreading, Synchronization and Button-Interrupt Snapshot (Jetson TX2)

| Item | Program | What it does |
|---|---|---|
| 1 | `item1.c` | T1/T2 sum 1..50,000,000 in two halves (data parallel); T3 blinks LED 1 every 0.5 s (task parallel); LED 1 solid ON when done |
| 2 | `item2.c` | Thread A reads the light sensor ADC into a mutex-protected variable; Thread B counts to 10000 while bright, pauses while dark, and blinks LED 2 |
| 3 | `item3.cpp` + `button_driver/` | Button hardware interrupt -> `/dev/button` -> GStreamer camera frame -> JPEG snapshot with overlay, LED 3 shutter flash |

## Folder layout

```
Code/
  item1.c  item2.c  item3.cpp  lab8_led.h  Makefile
  setup_lab8.sh  cleanup_lab8.sh  README.md
  led_driver/      Lab 7 LED driver  (demo.ko  -> /dev/demo)
  adc_driver/      Lab 7 ADC driver  (spi_demo.ko -> /dev/spi_demo)
  button_driver/   Lab 8 button driver (button_dev.ko -> /dev/button)
```

## Wiring (J21 header)

| Signal | GPIO | Pin | Used by |
|---|---|---|---|
| LED 1 (+ resistor to GND) | 254 | 22 | item 1 |
| LED 2 (+ resistor to GND) | 398 | 29 | item 2 |
| LED 3 (+ resistor to GND) | 296 | 16 | item 3 |
| Button (other side to GND) | 481 | 18 | item 3 |
| MCP3008 CLK / MISO / MOSI / CS | 427 / 428 / 429 / 430 | 23 / 21 / 19 / 24 | item 2 |
| MCP3008 VDD, VREF | - | 1 (3.3 V) | item 2 |
| MCP3008 AGND, DGND | - | 6, 9 (GND) | item 2 |

The light sensor (photoresistor divider) goes to MCP3008 channel 0. Dark must give a **higher** ADC value than bright (the program treats `ADC >= 512` as dark).

LED 3 here is pin 16 / GPIO 296, **not** the Lab 7 "LED3" (GPIO 389, pin 33). To use other pins, edit `led_gpios[]` in `led_driver/demo.c` (LED 1-2) or `LED3_GPIO` at the top of `item3.cpp` (LED 3).

## Setup (first time only)

Copy the `Lab8` folder to the board, then fix Windows line endings and permissions. Skipping this causes `sudo: ./setup_lab8.sh: command not found` and strange Makefile errors.

```bash
cd ~/Lab8/Code
sed -i 's/\r$//' *.sh *.c *.cpp *.h Makefile */*.c */*.h */Makefile
chmod +x setup_lab8.sh cleanup_lab8.sh
```

## Build

```bash
make drivers     # kernel modules: demo.ko, spi_demo.ko, button_dev.ko
make             # user programs: item1, item2, item3
```

`item3` uses the OpenCV C++ API, so `make` compiles it with `g++` (the C++ front end of gcc). The Makefile picks `opencv4` or `opencv` automatically.

## Load the drivers

```bash
sudo ./setup_lab8.sh
ls -l /dev/demo /dev/spi_demo /dev/button      # all three must exist
```

The script loads the three modules and creates the device nodes. It also unloads Lab 7's `button_irq.ko` if present, because it uses the same GPIO 481.

## Run

Always use `sudo` (GPIO and device access).

**Item 1**
```bash
sudo ./item1
```
Expected: LED 1 blinks every 0.5 s during the calculation, then stays on.
```
T1    = 312500012500000
T2    = 937500012500000
Total = 1250000025000000
```

**Item 2**
```bash
sudo ./item2            # default threshold 512
sudo ./item2 600        # custom threshold
```
- Bright (ADC < threshold): Counter increases, LED 2 blinks every 0.5 s.
- Cover the sensor (ADC >= threshold): Counter freezes, LED 2 blinks every 2 s.
- Uncover: Counter continues from where it stopped.
- At 10000: LED 2 turns off and the program prints `Counter = 10000`.

**Item 3**
```bash
ITEM3_PIPELINE='nvarguscamerasrc ! video/x-raw(memory:NVMM),width=1280,height=720,framerate=30/1 ! nvvidconv ! video/x-raw,format=BGRx ! videoconvert ! video/x-raw,format=BGR ! appsink name=frames max-buffers=1 drop=true sync=false' sudo -E ./item3
```
Press the button. Each press saves `snapshots/<date>_<time>_<usec>_<event>.jpg` and prints:
```
Camera ready
Event 1, frame 57, saved snapshots/20261209_011118_680316_000001.jpg
```
LED 3 flashes for about 100 ms per snapshot. Press `Ctrl+C` to quit.

Camera selection:
```bash
# default: USB camera (v4l2src /dev/video0)

# CSI camera:
sudo env ITEM3_PIPELINE='nvarguscamerasrc ! video/x-raw(memory:NVMM),width=1280,height=720,framerate=30/1 ! nvvidconv ! video/x-raw,format=BGRx ! videoconvert ! video/x-raw,format=BGR ! appsink name=frames max-buffers=1 drop=true sync=false' ./item3
```
Messages you may see: `no valid camera frame yet` (pressed before the camera started), `save FAILED`, `event queue full, event dropped`, `Kernel event queue full: N button event(s) lost`.

## Clean up

```bash
sudo ./cleanup_lab8.sh     # unloads the modules, removes /dev nodes, releases GPIOs
```
Run it before re-running `make drivers` and `setup_lab8.sh` after changing driver code.

## Troubleshooting

| Problem | Fix |
|---|---|
| `sudo: ./setup_lab8.sh: command not found` | Run the line-ending / `chmod` commands in **Setup** |
| `[warn] cannot open /dev/demo` (LEDs only print text) | Drivers not loaded: run `sudo ./setup_lab8.sh`, and run the program with `sudo` |
| `Thread A: cannot open /dev/spi_demo` | Same as above; item 2 needs the ADC driver |
| `button_thread: cannot open /dev/button` | `button_dev.ko` not loaded; check `dmesg \| tail` |
| `insmod ... Device or resource busy` (button) | `sudo rmmod button_irq; echo 481 \| sudo tee /sys/class/gpio/unexport`, then rerun setup |
| `make drivers` fails | Kernel headers missing or code error: read the first error line |
| ADC always 0 or 1023 | Check MCP3008 VDD/VREF = 3.3 V, both grounds, and MISO/MOSI not swapped |
| Item 2 behaves backwards | Sensor wiring gives low ADC when dark: swap the divider or change the comparison in `item2.c` |
| Camera error | `ls /dev/video0` for USB; use `ITEM3_PIPELINE` for a CSI camera |
| LED never lights | Check polarity (long leg to the resistor/pin), resistor, GND, and the pin table above |

Environment overrides (for testing without hardware): `LED_DEV`, `ADC_DEV`, `BUTTON_DEV`, `ITEM3_PIPELINE`.