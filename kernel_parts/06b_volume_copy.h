#pragma once
// Portable, sector-backed FAT32 payload transfer. The kernel resolves the
// paths and publishes the destination directory entry only after success.
struct CopyPath {
    int port;
    const char* path;
    bool qualified;
};
static bool parse_copy_path(const char* text, int active, int physical, CopyPath& out) {
    if (!text || !*text) return false;
    const char* colon = strchr(text, ':');
    if (!colon) {
        if (active < 0 || active > RAMDISK_PORT) return false;
        out = {active, text, false};
        return true;
    }
    if (colon[1] != '/' || strchr(colon+1, ':')) return false;
    int port = -1;
    if ((colon-text == 3 && !strncmp(text,"ram",3)) ||
        (colon-text == 7 && !strncmp(text,"ramdisk",7))) port = RAMDISK_PORT;
    else if (colon-text >= 4 && !strncmp(text,"disk",4)) {
        const char* p = text+4;
        if (p == colon) port = physical;
        else {
            unsigned n=0;
            for (; p<colon; ++p) {
                if (*p<'0' || *p>'9') return false;
                n=n*10+(*p-'0');
                if (n>=32) return false;
            }
            port=(int)n;
        }
    }
    if (port < 0 || port > RAMDISK_PORT) return false;
    out = {port, colon+1, true};
    return true;
}

using CopySectorIO = int (*)(int, uint64_t, uint16_t, bool, void*);
struct CopyFatVolume {
    int port;
    uint64_t fat_start, data_start;
    uint32_t fat_sectors, max_cluster; // exclusive
    uint8_t sectors_per_cluster, fats;
    CopySectorIO io;
    static constexpr uint32_t EOC = 0x0fffffff;
    bool valid_cluster(uint32_t c) const { return c>=2 && c<max_cluster; }
    uint32_t cluster_bytes() const { return (uint32_t)sectors_per_cluster*512; }
    uint64_t data_lba(uint32_t c) const {
        return data_start+(uint64_t)(c-2)*sectors_per_cluster;
    }
    static bool end(uint32_t c) { return c>=0x0ffffff8 && c<=EOC; }
    static uint32_t decode(const uint8_t* p) {
        return (uint32_t)p[0] | ((uint32_t)p[1]<<8) |
               ((uint32_t)p[2]<<16) | ((uint32_t)p[3]<<24);
    }
    bool read_entry(uint32_t c, uint32_t& value) const {
        if (!valid_cluster(c) || c/128 >= fat_sectors) return false;
        uint8_t sector[512];
        if (io(port,fat_start+c/128,1,false,sector)) return false;
        value=decode(sector+(c%128)*4)&EOC;
        return true;
    }
    bool set_entry(uint32_t c, uint32_t value) const {
        if (!valid_cluster(c) || c/128 >= fat_sectors) return false;
        uint8_t sector[512];
        uint64_t lba=fat_start+c/128;
        // Read each table independently, preserving all unrelated entries.
        for (unsigned i=0;i<fats;i++) {
            if (io(port,lba+(uint64_t)i*fat_sectors,1,false,sector)) return false;
            uint8_t* p=sector+(c%128)*4;
            uint32_t v=(decode(p)&0xf0000000)|(value&EOC);
            for (unsigned j=0;j<4;j++) p[j]=(uint8_t)(v>>(8*j));
            if (io(port,lba+(uint64_t)i*fat_sectors,1,true,sector)) return false;
        }
        return true;
    }
    bool reserve(uint32_t& hint, uint32_t& result) const {
        uint8_t sector[512];
        uint32_t cached=0xffffffff;
        const uint32_t n=max_cluster-2;
        if (!valid_cluster(hint)) hint=2;
        uint32_t c=hint;
        for (uint32_t i=0;i<n;i++) {
            if (c/128!=cached) {
                cached=c/128;
                if (cached>=fat_sectors || io(port,fat_start+cached,1,false,sector)) return false;
            }
            if ((decode(sector+(c%128)*4)&EOC)==0) {
                // FAT1 and FAT2 should agree. Never allocate a cluster
                // claimed by another file in the mirror.
                bool available=true;
                for (unsigned j=1;j<fats;j++) {
                    uint8_t mirror[512];
                    if (io(port,fat_start+(uint64_t)j*fat_sectors+cached,1,false,mirror)) return false;
                    if (decode(mirror+(c%128)*4)&EOC) { available=false; break; }
                }
                if (available) {
                    if (!set_entry(c,EOC)) { set_entry(c,0); return false; }
                    result=c;
                    hint=c+1;
                    return true;
                }
            }
            if (++c>=max_cluster) c=2;
        }
        return false;
    }
    bool release_chain(uint32_t first) const {
        uint32_t c=first;
        for (uint32_t i=0; valid_cluster(c) && i<max_cluster-2; ++i) {
            uint32_t next;
            if (!read_entry(c,next) || !set_entry(c,0)) return false;
            if (end(next)) return true;
            c=next;
        }
        return first==0;
    }
};

enum class CopyPayloadResult { OK, SourceIO, DestinationIO, NoSpace, CorruptSource, CleanupFailed };

// Copies exactly the logical file bytes, even when the two FAT32 volumes
// use different cluster sizes. Scratch is bounded by two cluster buffers.
// A destination allocation is not visible as a file until its directory
// entry is committed by the caller.
static CopyPayloadResult copy_fat_payload(const CopyFatVolume& src,
        const CopyFatVolume& dst, uint32_t first, uint32_t size,
        uint8_t* sbuf, uint8_t* dbuf, uint32_t& dest_first) {
    dest_first=0;
    if (!size) return CopyPayloadResult::OK;
    uint32_t sc=first, snext=0, previous=0, hint=2;
    uint32_t remaining=size, sr=src.cluster_bytes(), dw=0;
    const uint32_t ss=src.cluster_bytes(), ds=dst.cluster_bytes();
    auto fail = [&](CopyPayloadResult reason) {
        bool cleaned=dst.release_chain(dest_first);
        dest_first=0;
        return cleaned ? reason : CopyPayloadResult::CleanupFailed;
    };
    while (remaining) {
        if (sr==ss) {
            if (!src.valid_cluster(sc)) return fail(CopyPayloadResult::CorruptSource);
            if (src.io(src.port,src.data_lba(sc),src.sectors_per_cluster,false,sbuf) ||
                !src.read_entry(sc,snext)) return fail(CopyPayloadResult::SourceIO);
            // Detect cycles, truncated chains, reserved clusters and a chain
            // which extends beyond the stated file size. Fail closed.
            if (remaining<=ss ? !CopyFatVolume::end(snext) : !src.valid_cluster(snext))
                return fail(CopyPayloadResult::CorruptSource);
            sr=0;
        }
        uint32_t n=ss-sr;
        if (n>ds-dw) n=ds-dw;
        if (n>remaining) n=remaining;
        memcpy(dbuf+dw,sbuf+sr,n);
        sr+=n; dw+=n; remaining-=n;
        if (sr==ss) sc=snext;
        if (dw==ds || !remaining) {
            if (dw<ds) memset(dbuf+dw,0,ds-dw);
            uint32_t dc=0;
            if (!dst.reserve(hint,dc)) return fail(CopyPayloadResult::NoSpace);
            if (dst.io(dst.port,dst.data_lba(dc),dst.sectors_per_cluster,true,dbuf)) {
                bool cleaned=dst.set_entry(dc,0);
                auto reason=fail(CopyPayloadResult::DestinationIO);
                return cleaned ? reason : CopyPayloadResult::CleanupFailed;
            }
            if (!previous) dest_first=dc;
            else if (!dst.set_entry(previous,dc)) {
                // The primary FAT link might have succeeded even if the
                // mirror failed, so try reconnecting EOC before freeing.
                bool unlinked=dst.set_entry(previous,CopyFatVolume::EOC);
                bool cleared=unlinked && dst.set_entry(dc,0);
                auto reason=fail(CopyPayloadResult::DestinationIO);
                return cleared ? reason : CopyPayloadResult::CleanupFailed;
            }
            previous=dc;
            dw=0;
        }
    }
    return CopyPayloadResult::OK;
}
