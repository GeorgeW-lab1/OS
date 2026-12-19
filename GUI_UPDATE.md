# GUI application update

Right-click an empty desktop area to launch Text Editor, Web Browser, Driver Kit or File Explorer. The guest programs retain their existing graphical canvas and mouse/keyboard ABI. Terminal commands `editf`, `web`, `driverkit`, `gui_demo` and `gfx_demo` remain available.

Build on Linux or WSL using the README prerequisites, including mtools. Run `make world` (or `make` with dependencies already installed). Both now install GUI programs, headers and sample pages through `webdisk`. For an existing disk, `make webdisk` refreshes application files without formatting it. Rebuild the kernel/ISO for the new desktop menu. The old ISO was removed from this source update so it cannot be mistaken for the new kernel. Rebuild it.

Editor: use the filename field and Open/Save/New/Quit buttons. Browser: enter a URL or local filename and click Go; Back, Home and Quit are available. HTTP and certificate-verified TLS 1.2 HTTPS use separate commands in the kernel networking ABI. The editor supports 512,000 document bytes (500 KiB). Browser canvas is fixed at 320x200 and scaled by the existing window manager.

Current update validation: web and editf compiled with GCC and TCC in i386 mode, linked with tcc_guest.ld and tested by host-side URL/editor tests. The full new ISO and interactive QEMU boot were not tested. Linker reports RWX load segments, consistent with the existing guest linker script.
