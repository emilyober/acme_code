# ACME PAN1770 Firmware

## Overview

This project uses the Panasonic PAN1770 microcontroller with Zephyr and **nRF Connect SDK v3.4.0**.

The firmware is designed to:

- Read temperature from a TMP117 sensor over I²C.
- Transmit temperature data over SPI.
- Send temperature readings to a phone using BLE notifications.

The code was originally developed on the **PAN1770 evaluation board**.

## Project Files

- `src/main.c` — Main application containing the I²C, SPI, and BLE functions.
- `prj.conf` — Enables the required Zephyr features.
- `CMakeLists.txt` — Configures the application build.
- `boards/pan1770_evb.overlay` — Enables SPI3 on the evaluation board.
- `README.md` — Project instructions and testing status.

The complete project is needed to build the firmware, not just `main.c`.

## How the Code Works

The main program:

1. Initializes the SPI and I²C controllers.
2. Starts Bluetooth advertising as `PAN1770_ACME`.
3. Attempts to read temperature from the TMP117 using I²C.
4. Converts the temperature into degrees Celsius.
5. Sends the temperature as bytes over SPI.
6. Sends the temperature over BLE if a phone has subscribed.
7. Waits 100 ms before repeating the process.

### Test Fallback

If the TMP117 does not respond:

- The program uses a simulated temperature of 23.50 °C.
- SPI transmits the test pattern `AA 55 AA 55`.
- BLE sends the fallback temperature.

This allows basic testing without the physical temperature sensor.

## How to Build and Run

### 1. Open the project

1. Install VS Code with the nRF Connect extension.
2. Install or select **nRF Connect SDK v3.4.0**.
3. Clone or download the GitHub repository:
   https://github.com/emilyober/acme_code
4. Open the `pan1770_spi_test` folder in VS Code.

### 2. Create a build configuration

1. Open the **nRF Connect** extension in VS Code.
2. Under Applications, add the `pan1770_spi_test` project if it is not already listed.
3. Select **Add Build Configuration**.
4. Select the appropriate PAN1770 evaluation-board target.
5. Make sure the application uses the correct board overlay and `prj.conf`.
6. Build the application.

For the original evaluation board, the project uses the `pan1770_evb` board configuration.

For the custom PCB, the board configuration and pin assignments must first be checked against the schematic.

### 3. Connect the board

For the PAN1770 evaluation board:

1. Connect the board to the computer through the **SEGGER J-Link USB** connection.
2. Make sure the board is powered.
3. Confirm the debugger is detected by the nRF Connect extension.

For the custom PCB, use the appropriate SWD programming connection and verify the board's power supply before connecting the programmer.

### 4. Flash the firmware

1. Select the completed build in the nRF Connect extension.
2. Choose **Flash**.
3. Select the correct connected debugger if prompted.
4. Check the output for programming errors.

After flashing, the firmware starts automatically. Reset the board if necessary.

### 5. Test Bluetooth

1. Open the **nRF Connect for Mobile** app on a phone.
2. Start scanning for nearby BLE devices.
3. Find `PAN1770_ACME`.
4. Connect to the device.
5. Find the custom temperature service and characteristic.
6. Enable notifications using the notification arrow.

The phone should receive messages in a format such as:

`TEMP=23.50`

If the TMP117 is not connected, this is a simulated fallback value rather than a sensor measurement.

### 6. Test SPI

To observe SPI communication on the evaluation board, connect an oscilloscope to:

- **SCK:** P0.15 / Arduino D13
- **MOSI:** P0.13 / Arduino D11
- **GND:** Board ground

When the TMP117 is unavailable, the firmware sends `AA 55 AA 55`, producing clock and data pulses that can be observed on the oscilloscope.

When the TMP117 responds successfully, the updated firmware sends two bytes representing the temperature instead.

These pin assignments are for the evaluation-board configuration and must be verified for the custom PCB.

### 7. Check debug output

The firmware uses `printk()` to report startup messages, I²C read errors, SPI transmissions, and BLE notifications.

Use a console supported by the board's configured logging backend to view the output, if available.

Example messages:

```text
ACME PAN1770 demo starting
I2C0 ready
SPI3 ready
Bluetooth ready
Advertising as PAN1770_ACME
TMP117 read failed: ...
SPI sent: AA 55 AA 55
Temperature: TEMP=23.50 C
```

## Current Testing Status

- BLE advertising, connection, and notifications were previously tested using a phone.
- SPI clock and MOSI signals were previously verified using an oscilloscope.
- TMP117 I²C reading code is written but has not been verified with the physical sensor.
- Temperature-to-SPI transmission has been added but has not yet been hardware-tested.
- Actual SPI flash-memory storage is not implemented.
- TMP117 high/low temperature thresholds and ALERT handling are not yet implemented.

## Before Programming the Custom PCB

Verify the following against the final PCB schematic:

- SPI and I²C peripheral and pin assignments.
- TMP117 I²C address and pull-up connections.
- Flash-memory part number and chip-select pin.
- Power-supply voltage compatibility.
- SWD programming and debugging connections.
- Correct Zephyr board configuration and devicetree overlay.

The existing firmware and overlay were developed for the PAN1770 evaluation board. Changes may be necessary for the custom PCB.

## Notes

The updated firmware is intended as a development starting point. The temperature-to-SPI connection has not been hardware-tested, and the SPI transmission does not yet write readings to flash memory.

Keep the previously tested firmware version available for reference during hardware bring-up.
