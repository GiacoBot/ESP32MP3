# Hardware

This folder contains the hardware design files for the project's custom development board.
Each hardware revision is organized in its own subfolder to keep designs clean, traceable, and easy to reference.

### Dev boards

* **Devboard Rev1.0** – First prototype of the dev board, and the one the firmware is tested on. Includes schematics, PCB layout, Gerber files, and BOM. Its buttons only work with the correction described [below](#buttons-of-rev10).
* **Devboard Rev1.1** – Updated revision that corrects the buttons. **Recommended for new builds**, although it has not been tested on a real board yet. The connections of everything else are the same, but ENTER, LEFT and DOWN are on other pins of the ESP32, so it needs its own version of the firmware.

The development board is a semi-finished prototype, created to also validate the electrical design of the battery-charging circuitry and the buck-boost voltage regulation stage.
Its purpose is to verify the power system and provide a convenient and compact development board.

### Buttons of Rev1.0

The footprint of the five buttons (UP, DOWN, LEFT, RIGHT and ENTER) is wrong: ground and signal are on pins that are always connected inside the button. With all four pins soldered, every button is always pressed.

To make them work, solder only **two pins on a diagonal** of each button, and cut the other two before mounting it. Either diagonal is fine.
