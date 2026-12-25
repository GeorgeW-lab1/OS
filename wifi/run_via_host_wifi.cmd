@echo off
cd /d "%~dp0.."
where qemu-system-i386.exe >nul 2>&1 || (echo Add QEMU to PATH first. & exit /b 1)
if not exist main.iso (echo Build main.iso first. & exit /b 1)
if not exist disk.img (echo Build disk.img first. & exit /b 1)
echo Host must already be connected to Wi-Fi; RTOS++ uses QEMU virtual Ethernet.
echo In RTOS++: open Wi-Fi Settings, Renew DHCP, Test HTTPS, Open Browser.
qemu-system-i386.exe -M q35 -cpu max -rtc base=utc -m 2048M -vga std -drive id=cd0,file=main.iso,format=raw,if=none,media=cdrom -drive id=disk0,file=disk.img,format=raw,if=none -device ahci,id=ahci -device ide-cd,drive=cd0,bus=ahci.0 -device ide-hd,drive=disk0,bus=ahci.1 -nic user,model=e1000 -boot d
