#ifndef MAINTENANCE_H
#define MAINTENANCE_H

#include <Arduino.h>

// Firmware update over the USB serial port, without holding any button.
//
// Every boot listens on the serial port for a short time BEFORE touching SD,
// display or Bluetooth. If the host (tools/device.py) sends the magic line,
// the firmware stays in maintenance mode and accepts a new image, written to
// the inactive OTA slot. Because this runs first, the board stays reachable
// even if the rest of the application is broken.
//
// A new image must prove itself: until confirmWhenHealthy() marks it valid,
// any reset makes the bootloader go back to the previous firmware.
namespace Maintenance {

// True if the host asked for maintenance mode within window_ms.
bool requestedAtBoot(uint32_t window_ms = 250);

// Serves update commands. Never returns: restarts when done, or after a
// minute without commands.
[[noreturn]] void run();

// Receives a file on the serial port and writes it to the SD card, to try the
// player with known audio (see "test" in SerialConsole).
bool receiveFile(const char* path, size_t size, uint32_t baud);

// Call from loop(): confirms a freshly installed firmware once it has been
// running for a while.
void confirmWhenHealthy();

// True while the running firmware has not been confirmed yet.
bool isPendingVerify();

// Short id of the running firmware (first 16 hex digits of the ELF SHA-256).
const char* firmwareId();

}  // namespace Maintenance

#endif  // MAINTENANCE_H
