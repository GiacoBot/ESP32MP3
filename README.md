# **ESP32 MP3**

A self-built, portable MP3 player based on ESP32, combining a custom hardware design with an intuitive software interface. It reads music from an SD card, streams audio to any Bluetooth audio device, and is controlled via an OLED display and physical buttons.

<p align="center">
<img src="images/front_back_rev1.1.png" alt="Project Photo" width="75%">
</p>

## **Introduction**

This project evolved from a simple software experiment. The initial version was merely a proof-of-concept for Bluetooth audio streaming from an ESP32. Driven by the desire to create a complete and presentable product, I designed and built a custom dev board, developing an entire graphical and physical user interface from scratch.

The result is a functional and integrated device, demonstrating expertise in both hardware design (PCB design with KiCad) and complex firmware development (modular C++ architecture).

## **✨ Key Features**

#### **Hardware**

*   **Custom Dev Board (Rev 1.1)**: Development board entirely designed with KiCad to house all components compactly and functionally.
*   **0.96" OLED Display**: Monochrome screen (SSD1306 128x64) for a clear, low-power user interface.
*   **Physical Controls**: Interface navigation is managed by 5 physical buttons (Up, Down, Left, Right, Enter).
*   **MicroSD Card Storage**: A MicroSD card slot allows easy loading and playback of your music library.
*   **Power Management**: Power circuit with support for Li-Ion batteries and USB-C charging.

#### **Software**

*   **Bluetooth Audio Streaming (A2DP Source)**: Connects to Bluetooth headphones and speakers for high-quality wireless playback. Their buttons and volume work too.
*   **Many Audio Formats**: MP3, FLAC, AAC (`.m4a`, `.aac`) and WAV, mono or stereo, at any common sample rate. Tracks follow each other without a gap.
*   **Multi-screen User Interface**:
    *   **Bluetooth Device Selection**: Scans for nearby audio devices and manages the connection.
    *   **Track Selection**: Allows browsing the complete playlist of songs on the SD Card.
    *   **Now Playing**: Displays song title, artist, album, and a progress bar with the real length of the track.
    *   **Volume Control**: Adjusts the playback volume directly from the interface.
*   **Track Library**: Keeps the tags and the length of every song in an index on the SD card. On startup only new or modified files are read.
*   **Intuitive User Input**: Buttons react immediately, and long lists scroll faster while a button is held.
*   **Modular Firmware Architecture**: Each class has one job (audio engine, Bluetooth, library, player, interface, display, buttons), making the system scalable, maintainable, and easy to debug.

## **⚙️ Hardware Details**

The development board was designed in KiCad to integrate the ESP32 with all necessary modules. The design is optimized for manual assembly and for use as a portable device.

<p align="center">
<img src="images/PCB_3D.png" alt="Project Photo" width="50%">
</p>

*   **Design Software**: KiCad
*   **Main Processor**: ESP32-WROOM-32E module
*   **Display**: 0.96 inch (128x64) SSD1306 I2C/SPI OLED module
*   **Storage**: Standard MicroSD card reader
*   **Hardware Repository**: KiCad project files (schematics, PCB, and libraries) are available in the [`/Hardware/devboard Rev1.1`](/Hardware/devboard%20Rev1.1/) folder.

## **💻 Software Details**

The firmware is developed using the Arduino framework within PlatformIO, which simplifies dependency management and compilation.

*   **Framework**: Arduino / PlatformIO
*   **Key Libraries**:
    *   **[`U8g2`](https://github.com/olikraus/U8g2)**: Excellent library for managing monochrome displays.
    *   **[`arduino-libhelix`](https://github.com/pschatzmann/arduino-libhelix)**: Provides the MP3 and AAC decoders based on Helix.
*   **Architecture**:
    *   `AudioEngine` runs in its own task: it reads the SD card, decodes, converts everything to 44.1 kHz stereo and keeps about 3 seconds of music ready in memory. The decoders are in `src/audio` and do not depend on Arduino.
    *   `BluetoothManager` works directly on the Espressif Bluetooth stack, which takes the samples from that buffer. A slow card or a heavy file never delay the connection.
    *   `MusicPlayer` decides what to play, `TrackLibrary` knows all the songs, `UserInterface` handles the screens and the buttons, `DisplayManager` draws.

## **🚀 Getting Started**

> [!NOTE]  
> If you want to try a simplified version of the project, you can try the alpha version, a proof of concept that only requires a breakout module for the micro SD and an ESP32 board. Follow the `README` in the alpha version for instructions.

#### **1. Hardware Prerequisites**

*   The assembled Dev Board.
*   A MicroSD card formatted as FAT32 with your music, in any folder structure:

    | Format | Limits |
    | --- | --- |
    | MP3 | 16 to 48 kHz, any bitrate, constant or variable |
    | FLAC | up to 24 bit and 96 kHz |
    | AAC (`.m4a`, `.aac`) | up to 48 kHz. HE-AAC is not tested; ALAC and files with DRM are not supported |
    | WAV | up to 32 bit and 96 kHz |

*   A USB-C cable to upload the firmware.

#### **2. Software Setup**

The project is designed to be compiled with PlatformIO in Visual Studio Code.

1.  **Install VS Code and PlatformIO**: Follow the [official PlatformIO guide](https://platformio.org/install/ide?install=vscode).
2.  **Clone the Repository**:
    ```bash
    git clone https://github.com/GiacoBot/ESP32MP3.git
    cd ESP32MP3
    ```
3.  **Initialize Submodules**: The audio decoders are included as a Git submodule.
    ```bash
    git submodule update --init --recursive
    ```

#### **3. Compile and Upload**

1.  **Open the Project**: In VS Code, open the project folder. Make sure to open the `Software` subfolder.
> [!IMPORTANT]  
> The PlatformIO project is located within the `Software` folder. When you open this project in VS Code, make sure you open the `Software` directory, not the root of the repository, to ensure PlatformIO can find all the necessary files.

1.  **Change Board settings**: Modify the `src/settings.h` file to match your hardware configuration if necessary (e.g., pin assignments).
2.  **Compile and Upload**: Use the PlatformIO commands (down arrow on the status bar) to build and upload the firmware to the board.
    *   **First installation** (or recovery of a board that no longer starts): upload the `recovery` environment with `pio run -e recovery -t upload` and, when asked, hold **ENTER** until it is detected.
    *   **From then on** the normal upload goes through the running firmware, with no button to press. If a new firmware does not run properly for 15 seconds, the next restart brings back the previous one.
    *   `Software/tools/device.py` can also send commands to the player over USB (`cmd help`) and read its log.

## **📸 Gallery**

Various screenshots of the user interface:

<p align="center">
<img src="images/menus.png" alt="Project Photo" width="100%">
</p>

## **📜 License**

This project is released under the GPL-3.0 License. See the [LICENSE](LICENSE) file for more details.
