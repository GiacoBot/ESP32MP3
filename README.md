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
*   **Artists, Albums and Songs**: The music is sorted by its tags, wherever the files are on the card. The songs of an album keep their order.
*   **Playlists**: Favorites are chosen on the player, and any `.m3u` file made on a computer works too.
*   **Shuffle**: Every song of the list plays once before the list starts again.
*   **Picks up where you left off**: After switching on, it connects to the last speaker used and plays the last song again, from the same list.
*   **Now Playing screen**: Song title, artist, album, and a progress bar with the real length of the track. The display dims when it is not used.
*   **Track Library**: Keeps the tags and the length of every song in an index on the SD card. On startup only new or modified files are read.
*   **Five Buttons**: They react immediately, and long lists scroll faster while a button is held. See [Using the Player](#using-the-player).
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
    *   `TrackLibrary` knows all the songs of the card, `MusicLists` arranges them by artist, album and playlist. `MusicPlayer` decides what to play, and `SavedState` remembers it when the power goes off.
    *   `UserInterface` handles the pages and the buttons, `DisplayManager` draws.
*   **Tests**: `Software/test` checks on a computer, without the board, the decoders and the tags (`python test/decoders/run.py`) and the lists, the shuffle and the playlists (`python test/lists/run.py`). They need clang or gcc, and the first one also ffmpeg.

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

> [!IMPORTANT]
> The firmware is tested on the **Rev 1.0** board. On **Rev 1.1** the LEFT, DOWN and ENTER buttons are connected to other pins, so it has its own version, which nobody has tried on a real board yet. The revision is printed on the board.

#### **Installing Without Compiling**

Each release has a ready-made file for each board, which can be installed from the browser:

1.  Download the `.bin` file for your board from the [releases](https://github.com/GiacoBot/ESP32MP3/releases).
2.  Connect the board to the computer and open [ESP Tool](https://espressif.github.io/esptool-js/), by Espressif, with Chrome or Edge.
3.  On Rev 1.0, hold **ENTER** on the board. Click **Connect**, choose the serial port, and release ENTER only when the page shows the type of the chip. Without ENTER the page may seem to work, but nothing is written.
4.  Set the flash address to `0x0`, choose the file and click **Program**.
5.  When it has finished, disconnect the board and connect it again.

The music and the playlists on the card are not touched. The player only forgets the last song and the speakers it knows, which must be paired again. If no serial port appears on Windows, install the driver of the CH340 USB chip.

The rest of this chapter is only needed to compile the firmware.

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

1.  **Change Board settings**: Choose the environment of your board: `esp32dev` for Rev 1.0, `rev1_1` for Rev 1.1. For other hardware modify the `src/settings.h` file (e.g., pin assignments). The brightness of the display and the time before it dims are there too.
2.  **Compile and Upload**: Use the PlatformIO commands (down arrow on the status bar) to build and upload the firmware to the board.
    *   **First installation** (or recovery of a board that no longer starts): upload the `recovery` environment (`rev1_1_recovery` for Rev 1.1) with `pio run -e recovery -t upload` and, when asked, hold **ENTER** until it is detected.
    *   **From then on** the normal upload goes through the running firmware, with no button to press. If a new firmware does not run properly for 15 seconds, the next restart brings back the previous one.
    *   `Software/tools/device.py` can also send commands to the player over USB (`cmd help`) and read its log.

<a id="using-the-player"></a>

## **🎛️ Using the Player**

There are only two places to know: the **Now Playing** screen, where the player normally stays, and the **menu**, which opens by holding **ENTER**.

#### **Buttons**

| Button | Now Playing | Menu and lists |
| --- | --- | --- |
| **UP** / **DOWN** | Volume | Move. Hold to scroll, faster and faster |
| **LEFT** | Previous song | Go back one page |
| **RIGHT** | Next song | Open, like ENTER ¹ |
| **ENTER** | Play / pause | Open or confirm |
| **Hold ENTER** | **Open the menu** | On a song: its options |
| **Hold LEFT** | – | **Return to Now Playing** |

¹ Not in the Bluetooth page, where only ENTER connects and disconnects.

If you get lost, hold **LEFT**: it always brings you back to Now Playing, and the music never stops.

#### **Now Playing**

<p align="center">
<img src="images/ui/now_playing.png" alt="Now Playing: song, artist, album, icons and progress bar" width="40%">
<img src="images/ui/volume.png" alt="The volume bar in place of the progress bar" width="40%">
</p>

*   The first line shows the list being played and the place of the song in it. When the music is not playing, it says why (`Paused`, `No speaker`, `Connecting...`) and reminds you how to open the menu.
*   The **heart** marks a favorite song, the **crossed arrows** mean that shuffle is on.
*   When the volume changes, its bar replaces the progress bar for a moment. This also happens when you change it from the headphones.
*   At the end of a list the player starts it again.

#### **Map of the Menu**

```text
Now Playing
└── hold ENTER ── Menu
                  ├── Artists ──── All the songs, or one album ── songs
                  ├── Albums ───── songs, in the order of the album
                  ├── Songs ────── all of them, by title
                  ├── Playlists ── Favorites, and your .m3u files ── songs
                  ├── Shuffle: on / off
                  ├── Add to Favorites / Remove from Favorites   (the current song)
                  └── Bluetooth ── speakers and headphones

On any song:  ENTER       plays it, and the rest of the list follows
              hold ENTER  opens its options: Play, Add to Favorites,
                          Go to the album, Go to the artist
```

An artist with only one album opens directly on the songs. In a list, a small arrow marks the song being played.

| Menu | An artist | An album |
| :---: | :---: | :---: |
| <img src="images/ui/menu.png" alt="Menu"> | <img src="images/ui/artist.png" alt="The albums of an artist"> | <img src="images/ui/songs.png" alt="The songs of an album"> |
| **Options of a song** (hold ENTER) | **Playlists** | **Bluetooth** |
| <img src="images/ui/song_options.png" alt="Options of a song"> | <img src="images/ui/playlists.png" alt="Playlists"> | <img src="images/ui/bluetooth.png" alt="Speakers and headphones found"> |

#### **Connecting Speakers and Headphones**

1.  Put the headphones in pairing mode. The first time, the player already opens on the Bluetooth page. Later, go to **Menu → Bluetooth**.
2.  Choose them with **UP** / **DOWN** and press **ENTER**. The music starts by itself.

From then on there is nothing to do: the player calls the last headphones used when it is switched on, and again every 15 seconds if they go away. When they come back the music continues, unless you had paused it. Opening the Bluetooth page while connected offers **Disconnect**; after that, the player does not call them again until it is restarted or you choose them from the list, where they are always the first.

#### **Playlists**

*   **Favorites**: to add the song you are listening to, use **Add to Favorites** in the menu. For any other song, hold **ENTER** on it in a list. The same item removes it.
*   **From a computer**: copy a `.m3u` or `.m3u8` file to the card, in any folder. Most music programs can save one, or you can write it with a text editor, one song per line, with paths that start from the folder of the playlist:

    ```text
    Antonio Vivaldi/The Four Seasons/01 - Spring.mp3
    W. A. Mozart/Requiem/02 - Lacrimosa.flac
    ```

    The name of the file is the name of the playlist. Songs that are not on the card are skipped.

#### **Good to Know**

*   The last song, its list and shuffle are remembered when the player is switched off. The song starts from its beginning, once the speaker is connected.
*   After 30 seconds without pressing a button the display dims. The next press lights it up again, and also does its normal action.
*   The artist and album pages use the tags of the files. Songs without tags are in **Unknown artist** and **Unknown album**, at the end of the lists, and show the name of the file as title.
*   After changing the files on the card, restart the player: only the new ones are read.

## **📜 License**

This project is released under the GPL-3.0 License. See the [LICENSE](LICENSE) file for more details.
