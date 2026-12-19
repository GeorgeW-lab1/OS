# Explorer executable launch hardening

- Direct deferred ELF launch bypasses shell command parsing and truncation.
- Explorer reads only the ELF magic prefix and uses the absolute file path.
- ELF reads use non-halting allocation, reject incomplete reads, and validate file size, program header table, segment arithmetic and entry range.
- Restore the 4 KiB reserved page for Bochs GDT/IDT/stubs; previously zero, which allowed emulator setup to overwrite guest instructions.
- Avoid creating executable windows beyond the window limit.

Validation: 32-bit kernel translation unit compiled with temporary minimal freestanding header shims (host lacks multilib C++ headers). No full link or emulator boot performed. Existing ISO is stale; rebuild with `make world` before testing. Bochs direct memory mapping still lacks complete guest address isolation; arbitrary executables can still crash the kernel. Test trusted OS-built guest executables only.
