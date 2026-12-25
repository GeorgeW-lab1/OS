#pragma once
// Multiboot-loaded, writable FAT32 block device. Module memory is reserved
// by the bootloader and never enters RTOS++'s statically allocated heap.
struct RamDiskDevice {
    uint8_t* data = nullptr;
    uint32_t sectors = 0;
    bool attach(void* ptr, uint32_t bytes) {
        if (!ptr || bytes < 512 || (bytes & 511)) return false;
        uint8_t* p = (uint8_t*)ptr;
        auto u16 = [&](unsigned n) -> uint32_t { return p[n] | ((uint32_t)p[n+1] << 8); };
        auto u32 = [&](unsigned n) -> uint32_t { return u16(n) | (u16(n+2) << 16); };
        uint32_t spc = p[13], reserved = u16(14), fatsz = u32(36);
        uint32_t total = bytes / 512;
        if (p[510] != 0x55 || p[511] != 0xaa ||
            memcmp(p+82, "FAT32   ", 8) || u16(11) != 512 ||
            !spc || spc > 128 || (spc & (spc-1)) || !reserved ||
            p[16] != 2 || u16(22) || u16(19) || u16(17) ||
            u32(32) != total || u32(44) != 2 ||
            fatsz == 0 || reserved >= total || fatsz > (total-reserved)/2)
            return false;
        uint32_t clusters = (total-reserved-2*fatsz)/spc;
        if (clusters < 65525 || fatsz*128ull < (uint64_t)clusters+2) return false;
        data = p;
        sectors = total;
        return true;
    }
    int transfer(uint64_t lba, uint16_t count, bool write, void* buffer) {
        if (!data || !buffer || !count || lba >= sectors || count > sectors-lba)
            return -1;
        uint8_t* address = data + (uint32_t)lba * 512u;
        uint32_t bytes = (uint32_t)count * 512u;
        if (write) memmove(address, buffer, bytes);
        else memmove(buffer, address, bytes);
        return 0;
    }
};
static constexpr int RAMDISK_PORT = 32; // not an AHCI port
static RamDiskDevice g_ramdisk;
