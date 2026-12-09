# RTTY 45.45 Modem (Windows XP – Windows 11)

A lightweight, single-executable, zero-external-dependency Windows GUI application for encoding and decoding standard **45.45 baud US-TTY RTTY** audio (**2125 Hz Mark** / **2295 Hz Space**, 170 Hz shift, 5-bit Baudot, 1 start bit, 1.5 stop bits).

## Highlights

* **Runs on Windows XP SP2/SP3 through Windows 11** (`x86` 32-bit, `/arch:IA32` no-SSE2 required, PE subsystem `5.01`, statically linked CRT `/MT`).
* **Zero third-party DLL dependencies** — uses only core OS libraries shipped with every version of Windows (`kernel32`, `user32`, `gdi32`, `winmm`, `comdlg32`, `comctl32`, `shell32`).
* **Transmit (TX):**
  * Load `.txt` files (or type/paste text, or drag-and-drop a `.txt` file onto the window).
  * Transmit directly to any Windows sound card output via continuous-phase FSK (zero clicks).
  * Export directly to standard 44.1 kHz 16-bit mono PCM `.wav` files.
  * UOS-universal Baudot shift encoding (compatible with both UOS-ON and UOS-OFF receivers).
* **Receive (RX):**
  * Live sound-card capture & real-time decoding into a scrolling text stream.
  * Offline `.wav` file decoding (supports 8/16-bit PCM and 32-bit float WAVs, mono or stereo, 8–96 kHz; drag-and-drop `.wav` files directly onto the window).
  * Dual-tone quadrature (I/Q) matched-filter FSK demodulator (`17.647 ms` = `3 / 170 Hz` exact cross-tone null window) with Automatic Threshold Correction (ATC), adjustable Squelch, and live Mark/Space tuning meter.
  * **Auto-Log to `.txt`** mode continuously appends and flushes decoded text directly to a chosen `.txt` file in real time.
  * **Save Decoded `.TXT`…** saves the full receive buffer at any time.
* **High-Contrast Interface:**
  * One-click toggle between **High-Contrast Dark** (21:1 pure white on black text panes) and **High-Contrast Light** (21:1 pure black on white text panes).
  * Adjustable bold monospace font sizes (`M` / `L` / `XL`, `Consolas` with automatic `Lucida Console` fallback on Windows XP).
  * High-DPI aware on Windows Vista–11 while remaining 100% XP-safe.

## Files

* `RTTY_Modem.exe` — Ready-to-run standalone executable (~153 KB).
* `main.c` — Native high-contrast Win32 GUI.
* `rtty_dsp.h` / `rtty_dsp.c` — US-TTY Baudot codec, CPFSK modulator, and quadrature matched-filter FSK demodulator.
* `wav_io.h` / `wav_io.c` — Pure-C RIFF/WAVE reader and writer.
* `audio_winmm.h` / `audio_winmm.c` — Multi-buffered WinMM (`waveOut` / `waveIn`) live audio engine.
* `test_rtty.c` — Automated loopback, WAV round-trip, AWGN noise, and squelch test suite.
* `build.bat` — One-click build script (Visual Studio 2017 x86 MSVC).

## Building from Source

Run `build.bat` (requires Visual Studio 2017 x86 C++ build tools, or adjust `VCVARS` inside `build.bat` to your MSVC installation):

```bat
build.bat
```

## Quick Usage

1. **Text → Audio:** Click **Load .TXT File…** (or drag-and-drop a `.txt` file), choose your **Output** audio device, and click **Transmit Audio** (or **Save .WAV File…** to export).
2. **Audio → Text:** Choose your **Input** audio device and click **Start Live RX** (or click **Decode .WAV File…** / drag-and-drop a `.wav` file). Adjust **Squelch** if needed so idle noise stays quiet.
3. **Saving Decoded Text:** Click **Save Decoded .TXT…** at any time, or enable **Auto-Log .TXT** before receiving to stream decoded characters directly to disk as they arrive.
