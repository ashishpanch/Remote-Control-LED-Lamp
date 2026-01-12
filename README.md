# Smart RGB Lamp and Remote

![Product Image](./PXL_20251124_213423317.jpg)

## Overall Circuit Diagram

![Circuit Diagram](./CircuitDiagram.png)

# The Lamp

### Description

The lamp, in essence is an addressible RGB strip with a display as output and a MPR121 capacitive touchpad and BLE Conectivity as the main user interface. The lamp is housed in a translucent 3D printed enclosure that diffuses the discrete LEDs while still allowing it to illuminate the space. The lamp is mounted on top of a laser-cut wooden box that is shaped to house the screen and interactive keypad. The base of the lamp contains the microcontroller and all of the perihperals outside the LED Strip.

The MPR121 touchpad allows for the user to toggle power, switch between static and dynamic modes with preset static colors and animations, and enter a date/time setup screen to adjust the date and time manually. The uLCD screen displays the current status, selected preset, and the live time and date. The lamp is also programmed to advertise a BLE Server, that when connected to automatically switches the LED Lamp into a remote control mode and allows for the remote to program the color being applied.

The animations are processed on the ESP32 MCU and currently include a comet trail, campfire sparks, raindrops emulation, pulse animation, and a smooth rainbow cycle. The lamp updates the Non-volatile memory with the current state, power status, color, dynamic animation frame, and date/time to make sure the lamp loads to the proper state and frame in case it is reset or powered off.

### Problems Encountered

In designing the lamp part of our project, one of the main problems I encountered was working with the uLCD screen. Specifically, one of the earlier problems was the display not starting correctly when initially turned on which required setting a hardware reset signal. Another issue with writing to the uLCD screen was when the screen was refreshing the ESP32 would stall briefly which caused the LED animations to pause on a frame. To counteract this, I updated how the screen refreshed by only rewriting the parts of the display that would need to change instead of the entire screen. This allowed for the screen to refresh and keep the animations running smoothly. The time/setup screen also ran into a few problems. Specifically, incorporating a user-friendly time/date setup interface consisted of adding a blinking cursor, keypad digit entry, validation, and undo/confirm behavior which required a small custom state machine. This also caused the ESP32 MCU to stall other operations, so we froze the current state in the time/date setup phase and loaded them in after exiting the screen.

Another challenge I encountered was managing NVS memory writing. Specifically, I wanted the animation frames to be updated continuously to ensure the proper frame would be loaded in case of a reset, but doing this could wear out the MCU flash and cause a memory risk. To solve this, I added a periodic timer to when the NVS state was stored. Finally, when setting up the MPR121 capacitive keypad I had to troubleshoot touchpad noise and false pressing. By using the auto-configuration mode that came with the library and only detecting inputs on rising edges, these issues were resolved effectively.

# The Remote

### Description

Typically cheap lamps and RGB strips will come with an included remote that only contains a preset set of colors and patterns. The idea behind this remote is that it will let you select any color value on a standard HSV color wheel.

While the button on the remote is held down, it will connect to the lamp and read data from the IMU. A vector is calculated from the x and y acceleration, the magnitude of which controls the brightness of the lamp, and the vector angle determines the RGB value on the color wheel. This RGB value is then transmitted to the lamp to be displayed. A single press of the button will initiate the connection and turn the lamp off.

After the button is released, the connection will close, and the ESP and IMU will go into sleep. The current draw in sleep at 5v was measured at 9mA, the majority of which is the current used to power onboard status LEDs. Before sleeping, the GPIO pin is reallocated as a wake interrupt, so the next time that the button is pressed, it will wake the ESP32 and start the process over again.

### Problems Encountered

In development of the software for the RGB lamp, there were several issues. The largest of which was managing peripherals and memory when entering and exiting from sleep mode.

From the start, I knew that I wanted to use a single button to both wake the microcontroller and to stay in control of the RGB color until the button was released. This required that I use the lower-level (as compared to the Arduino API) ESP-IDF functions to properly intialize and de-initialize the GPIO pin between sleep cycles.

Additionally, I ran into issues with de-initializing bluetooth before sleep. Calling the bluetooth library de-init() function caused a segmentation fault on the processor. I was only able to get it working by not fully de-initializing the peripheral, and only disabling specific parts of the hardware before sleep

# Peripherals

| Peripheral               | Purpose                                                                                                                                                  | Location |
|--------------------------|----------------------------------------------------------------------------------------------------------------------------------------------------------|-----------|
| NeoPixel LED Strip       | Programmable RGB Strip; Connected on ESP32 pin 10 to output colors and animations for the lamp.                                                          |   Lamp    |
| MPR121 Capacitive Keypad | Interactable Keypad on lamp base for users to control the lamp; Connected through I2C on pins 20 (SDA) and 21 (SCL).                                     |   Lamp    |
| Goldelox uLCD Display    | Main display that shows status, power, and allows for interactive Time setup page; Connects over UART on pins 18 (TX) and 19 (RX) and a reset on pin 5.  |   Lamp    |
| ICM-20948 IMU            | Measures acceleration for gesture color control; Connected through I2C on pins 19 (SDA) and 20 (SCL).                                                    |   Remote  |
| Button Input             | Wakes the mcu from sleep with an interupt to program the lamp remotely; connected to a GPIO wake pin.                                                    |   Remote  |
| Battery                  | Powers the handheld remote                                                                                                                               |   Remote  |



# Similarities to other Systems

Many of the already available RGB lamps on the market already use small microcontrollers in order to interpret signals from their touch surfaces and remotes and to control the PWM signals used for either addressable or single-LED RGB lamps.

Our system differs in that it uses a unique bluetooth controller that makes control of the LED color much easier and more granular. 

# Improvements

## Lamp
For future improvements, an area the lamp could be improved would be adding more features to make it a more refined product. One improvement would be adding an app that connects with the lamp on bluetooth for the phone to program the lamp from a phone, allowing the phone to select colors, animations and update the time remotely.

Another enhancment would be adding an integrated alarm feature with a wake up mode. To do this we would use the RTC that is currently used to create a gradually fading sunrise alarm to the set wake up time to wake people up gently.

Finally, a future enhancement involving adding a microphone peripheral could have sound reactive lighting and ambient lighting through an ambient light sensor. These addtitions would help refine our lamp further to compete with exsiting LED Lamps.

## Remote
Currently, the remote uses a large battery pack in order to provide 5V to the system. Using a different power regulator, the system could use a lower voltage and supply all power at 3.3V. The IMU chip natively runs at 1.8V, so an even lower voltage is possible with a different processor choice.

Additionaly, the sleep current does seem quite high for the remote. This could be improved by making sure that all sleep and power savings are enabled for the IMU, and by removing always-on power LEDs.
