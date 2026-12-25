// Host-only test for the same block-device code used by kernel.cpp.
#include <cstdint>
#include <cstring>
#include <cassert>
#include <cstdio>
#include <vector>
#include "../kernel_parts/06a_ramdisk.h"

int main(int argc, char** argv) {
    assert(argc==2);
    FILE* f=fopen(argv[1],"rb");
    assert(f);
    fseek(f,0,SEEK_END);
    auto bytes=ftell(f);
    rewind(f);
    std::vector<uint8_t> image(bytes);
    assert(fread(image.data(),1,image.size(),f)==image.size());
    fclose(f);
    RamDiskDevice invalid;
    assert(!invalid.attach(image.data(),512));
    assert(!invalid.attach(nullptr,bytes));
    assert(g_ramdisk.attach(image.data(),bytes));
    uint8_t data[1024], back[1024];
    assert(g_ramdisk.transfer(0,1,false,back)==0 && back[510]==0x55);
    assert(g_ramdisk.transfer(g_ramdisk.sectors-2,2,false,back)==0);
    memset(data,0x7b,sizeof(data));
    assert(g_ramdisk.transfer(g_ramdisk.sectors-2,2,true,data)==0);
    assert(g_ramdisk.transfer(g_ramdisk.sectors-2,2,false,back)==0);
    assert(memcmp(data,back,sizeof(data))==0);
    assert(g_ramdisk.transfer(g_ramdisk.sectors-1,2,true,data)==-1);
    assert(g_ramdisk.transfer(UINT64_MAX,1,false,data)==-1);
    assert(g_ramdisk.transfer(0,0,false,data)==-1);
    assert(g_ramdisk.transfer(0,1,true,nullptr)==-1);
    assert(g_ramdisk.transfer(g_ramdisk.sectors,1,false,data)==-1);
    puts("PASS: RAM block device attachment, read/write and end-of-device range checks.");
}
