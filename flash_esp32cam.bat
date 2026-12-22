@echo off
echo Flashing ESP32-CAM Hotspot Firmware (esp32_cam_firmware) onto COM6 at 57600 baud...
echo Make sure:
echo   1. IO0 is connected to GND on the ESP32-CAM
echo   2. UNO RES is connected to UNO GND
echo   3. Press the RST button on the ESP32-CAM when "Connecting..." appears
echo.

set BUILD_DIR=C:\ardino\Build\sketches\2C2DEAD99B89059B0CC06B766C0BCBAB
"C:\ardino\Arduino15\packages\esp32\tools\esptool_py\5.3.1\esptool.exe" --chip esp32 --port COM6 --baud 57600 --before default-reset --after hard-reset write-flash -z --flash-mode dio --flash-freq 80m --flash-size 4MB 0x1000 "%BUILD_DIR%\esp32_cam_firmware.ino.bootloader.bin" 0x8000 "%BUILD_DIR%\esp32_cam_firmware.ino.partitions.bin" 0xe000 "%BUILD_DIR%\boot_app0.bin" 0x10000 "%BUILD_DIR%\esp32_cam_firmware.ino.bin"

echo.
if %errorlevel% equ 0 (
    echo SUCCESS! Now REMOVE the IO0-to-GND wire and press RST on the ESP32-CAM!
    echo Look for Wi-Fi "ESP32-CAM-Attendance" ^(password: 12345678^).
) else (
    echo FAILED! Check that 5V/GND/U0R/U0T/IO0 wires are tight and press RST when "Connecting..." appears.
)
pause
