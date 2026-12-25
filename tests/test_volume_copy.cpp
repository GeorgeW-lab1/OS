// Host test of the exact sector-level copy implementation used by RTOS++.
#include <cstdint>
#include <cstring>
#include <cassert>
#include <cstdio>
#include <vector>
#include "../kernel_parts/06a_ramdisk.h"
#include "../kernel_parts/06b_volume_copy.h"

static std::vector<uint8_t> images[2];
static CopyFatVolume vols[2];
static int fail_port=-1;
static bool fail_on_data_write=false;
static unsigned writes_until_failure=0;
static int io(int port,uint64_t lba,uint16_t count,bool write,void* buffer) {
    int i=port==RAMDISK_PORT?0:port==1?1:-1;
    if (i<0 || !count || lba>=images[i].size()/512 ||
        count>images[i].size()/512-lba) return -1;
    if (write && fail_on_data_write && port==fail_port && lba>=vols[i].data_start) {
        if (writes_until_failure==0) { fail_on_data_write=false; return -1; }
        --writes_until_failure;
    }
    uint8_t* p=images[i].data()+lba*512;
    if (write) memcpy(p,buffer,count*512u);
    else memcpy(buffer,p,count*512u);
    return 0;
}
static void initialize(int i,unsigned spc,unsigned maxc=600) {
    unsigned fatsz=(maxc+127)/128;
    vols[i]={i==0?RAMDISK_PORT:1,32,32+2ull*fatsz,fatsz,maxc,(uint8_t)spc,2,io};
    images[i].assign((vols[i].data_start+(uint64_t)(maxc-2)*spc)*512,0);
    // Root directory owns cluster 2.
    assert(vols[i].set_entry(2,CopyFatVolume::EOC));
}
static uint32_t put_file(const CopyFatVolume& v,const std::vector<uint8_t>& data,
                         unsigned first=5) {
    unsigned n=(data.size()+v.cluster_bytes()-1)/v.cluster_bytes();
    for (unsigned i=0;i<n;++i) {
        unsigned c=first+i*2;
        assert(v.set_entry(c,i+1<n?c+2:CopyFatVolume::EOC));
        std::vector<uint8_t> buf(v.cluster_bytes());
        unsigned off=i*v.cluster_bytes();
        unsigned len=data.size()-off;
        if (len>v.cluster_bytes()) len=v.cluster_bytes();
        memcpy(buf.data(),data.data()+off,len);
        assert(v.io(v.port,v.data_lba(c),v.sectors_per_cluster,true,buf.data())==0);
    }
    return n?first:0;
}
static std::vector<uint8_t> extract(const CopyFatVolume& v,uint32_t c,unsigned size) {
    std::vector<uint8_t> out(size),buf(v.cluster_bytes());
    unsigned off=0;
    while (off<size) {
        assert(v.valid_cluster(c));
        assert(v.io(v.port,v.data_lba(c),v.sectors_per_cluster,false,buf.data())==0);
        unsigned n=size-off;
        if (n>v.cluster_bytes()) n=v.cluster_bytes();
        memcpy(out.data()+off,buf.data(),n);
        if (n<buf.size())
            for (unsigned j=n;j<buf.size();++j) assert(buf[j]==0);
        off+=n;
        assert(v.read_entry(c,c));
    }
    if (size) assert(CopyFatVolume::end(c));
    return out;
}
static std::vector<uint8_t> fat_bytes(int i) {
    auto& v=vols[i];
    return {images[i].begin()+v.fat_start*512,
            images[i].begin()+(v.fat_start+v.fats*v.fat_sectors)*512};
}
static void check_mirrors(int i) {
    auto& v=vols[i]; auto* a=images[i].data()+v.fat_start*512;
    assert(memcmp(a,a+v.fat_sectors*512,v.fat_sectors*512)==0);
}
static CopyPayloadResult transfer(int from,int to,uint32_t start,uint32_t size,uint32_t& result) {
    std::vector<uint8_t> s(vols[from].cluster_bytes()),d(vols[to].cluster_bytes());
    return copy_fat_payload(vols[from],vols[to],start,size,s.data(),d.data(),result);
}
int main() {
    CopyPath p{};
    assert(parse_copy_path("ram:/src/kernel.cpp",1,-1,p) && p.port==32 && !strcmp(p.path,"/src/kernel.cpp"));
    assert(parse_copy_path("ramdisk:/",1,-1,p) && p.port==32);
    assert(parse_copy_path("disk1:/foo",32,-1,p) && p.port==1);
    assert(parse_copy_path("disk:/foo",32,1,p) && p.port==1);
    assert(parse_copy_path("foo",32,1,p) && p.port==32 && !p.qualified);
    assert(!parse_copy_path("disk:/foo",32,-1,p));
    assert(!parse_copy_path("disk32:/foo",32,1,p));
    assert(!parse_copy_path("disk-1:/foo",32,1,p));
    assert(!parse_copy_path("ram:relative",32,1,p));
    assert(!parse_copy_path("ram:/bad:filename",32,1,p));
    initialize(0,2);
    initialize(1,8);
    std::vector<uint8_t> original(12345);
    for (unsigned i=0;i<original.size();i++) original[i]=(uint8_t)(i*37+13);
    uint32_t first=put_file(vols[0],original), out=0;
    auto source_image=images[0];
    assert(transfer(0,1,first,original.size(),out)==CopyPayloadResult::OK);
    assert(extract(vols[1],out,original.size())==original);
    assert(images[0]==source_image);
    auto disk_image=images[1];
    uint32_t roundtrip=0;
    assert(transfer(1,0,out,original.size(),roundtrip)==CopyPayloadResult::OK);
    assert(extract(vols[0],roundtrip,original.size())==original);
    assert(extract(vols[0],first,original.size())==original);
    assert(images[1]==disk_image);
    check_mirrors(0); check_mirrors(1);
    assert(transfer(0,1,0,0,out)==CopyPayloadResult::OK && out==0);
    puts("PASS: path parsing, RAM->disk and disk->RAM binary copy with unequal cluster sizes, empty file, preservation of source and matching FAT copies.");

    initialize(1,8,16);
    for (unsigned c=4;c<16;c++) assert(vols[1].set_entry(c,CopyFatVolume::EOC));
    auto before=fat_bytes(1);
    assert(transfer(0,1,first,original.size(),out)==CopyPayloadResult::NoSpace && out==0);
    assert(fat_bytes(1)==before);
    initialize(1,8);
    before=fat_bytes(1);
    fail_port=1; fail_on_data_write=true; writes_until_failure=1;
    assert(transfer(0,1,first,original.size(),out)==CopyPayloadResult::DestinationIO && out==0);
    assert(fat_bytes(1)==before);
    check_mirrors(1);
    assert(vols[0].set_entry(first,first));
    before=fat_bytes(1);
    assert(transfer(0,1,first,original.size(),out)==CopyPayloadResult::CorruptSource && out==0);
    assert(fat_bytes(1)==before);
    puts("PASS: full destination, simulated write failure and corrupt source cycle roll back unpublished FAT allocations.");
}
