#ifndef SERIAL_CONSOLE_H
#define SERIAL_CONSOLE_H

// Text commands on the serial port, to drive and inspect the player without
// touching the buttons (see tools/device.py). Type "help" for the list.
namespace SerialConsole {

// Call from loop(): executes the commands received so far, never blocks.
void poll();

}  // namespace SerialConsole

#endif  // SERIAL_CONSOLE_H
