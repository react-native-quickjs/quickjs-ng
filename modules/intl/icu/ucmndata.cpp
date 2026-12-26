// Takes the place of ICU's own source/common/ucmndata.cpp in the bundled flavors of Intl.
//
// ICU looks up each piece of its data by name in one package. Here the package is the one that pack.mjs writes: the pieces lie in blocks, the pieces
// of one language side by side, and a block is unpacked when something in it is first asked for. It then stays. ICU itself keeps what it has opened,
// so there is no moment at which a block could go.

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <new>

#include "unicode/utypes.h"
#include "unicode/udata.h"
#include "cstring.h"
#include "ucmndata.h"
#include "udatamem.h"
#include "icu-pack.h"
#include "zstd.h"

U_CFUNC uint16_t udata_getHeaderSize(const DataHeader *udh) {
    if (udh == nullptr) return 0;
    uint16_t x = udh->dataHeader.headerSize;
    return udh->info.isBigEndian == U_IS_BIG_ENDIAN ? x : (uint16_t)((x << 8) | (x >> 8));
}

U_CFUNC uint16_t udata_getInfoSize(const UDataInfo *info) {
    if (info == nullptr) return 0;
    uint16_t x = info->size;
    return info->isBigEndian == U_IS_BIG_ENDIAN ? x : (uint16_t)((x << 8) | (x >> 8));
}

namespace {

struct Item {
    uint32_t name;   // from the start of the names
    uint32_t block;
    uint32_t offset; // in the unpacked block
    uint32_t length;
};
struct Block {
    uint32_t offset; // from the start of the table of contents
    uint32_t packed; // 0: it is not compressed, and is used where it lies
    uint32_t size;
};
struct Toc {
    uint32_t items, blocks, itemsAt, blocksAt, namesAt;
};

// The package in the program, and another one that the program may have been given.
struct Package {
    const Toc *toc;
    std::atomic<uint8_t *> *unpacked; // of each block, NULL until it is needed
};
Package packages[2];
std::mutex lock;

template <typename T>
const T *at(const Toc *toc, uint32_t offset) {
    return reinterpret_cast<const T *>(reinterpret_cast<const char *>(toc) + offset);
}

const Item *find(const Toc *toc, const char *name) {
    const char *slash = strchr(name, '/'); // in front of it is the name of the package
    if (slash != nullptr && strncmp(name, "icudt", 5) == 0) name = slash + 1;
    const Item *items = at<Item>(toc, toc->itemsAt);
    const char *names = at<char>(toc, toc->namesAt);
    uint32_t low = 0, high = toc->items;
    while (low < high) {
        uint32_t mid = (low + high) / 2;
        int c = strcmp(name, names + items[mid].name);
        if (c == 0) return items + mid;
        if (c < 0) high = mid;
        else low = mid + 1;
    }
    return nullptr;
}

const uint8_t *blockData(const Toc *toc, uint32_t n) {
    const Block *b = at<Block>(toc, toc->blocksAt) + n;
    if (b->packed == 0) return at<uint8_t>(toc, b->offset);
    std::atomic<uint8_t *> *unpacked = packages[packages[0].toc != toc].unpacked;
    uint8_t *data = unpacked[n].load(std::memory_order_acquire);
    if (data != nullptr) return data;
    std::lock_guard<std::mutex> guard(lock);
    data = unpacked[n].load(std::memory_order_relaxed);
    if (data != nullptr) return data;
    // ICU reads its data in words of up to 8 bytes, at places aligned within the item; the packer puts items at multiples of 16.
    void *room = nullptr;
#ifdef _WIN32
    room = _aligned_malloc(b->size, 16);
#else
    if (posix_memalign(&room, 16, b->size) != 0) room = nullptr;
#endif
    if (room == nullptr) return nullptr;
    size_t n1 = ZSTD_decompress(room, b->size, at<char>(toc, b->offset), b->packed);
    if (ZSTD_isError(n1) || n1 != b->size) {
#ifdef _WIN32
        _aligned_free(room);
#else
        free(room);
#endif
        return nullptr;
    }
    unpacked[n].store(static_cast<uint8_t *>(room), std::memory_order_release);
    return static_cast<uint8_t *>(room);
}

} // namespace

U_CDECL_BEGIN
static const DataHeader *U_CALLCONV lookup(const UDataMemory *pData, const char *name, int32_t *pLength, UErrorCode *pErrorCode) {
    const Toc *toc = static_cast<const Toc *>(pData->toc);
    if (toc == nullptr) return pData->pHeader;
    const Item *item = find(toc, name);
    if (item == nullptr) return nullptr;
    const uint8_t *data = blockData(toc, item->block);
    if (data == nullptr) {
        *pErrorCode = U_MEMORY_ALLOCATION_ERROR;
        return nullptr;
    }
    *pLength = (int32_t)item->length;
    return reinterpret_cast<const DataHeader *>(data + item->offset);
}
static uint32_t U_CALLCONV entries(const UDataMemory *pData) {
    const Toc *toc = static_cast<const Toc *>(pData->toc);
    return toc != nullptr ? toc->items : 0;
}
U_CDECL_END
static const commonDataFuncs packFuncs = {lookup, entries};

static bool isPack(const DataHeader *h) {
    return h->dataHeader.magic1 == 0xda && h->dataHeader.magic2 == 0x27 && h->info.isBigEndian == U_IS_BIG_ENDIAN &&
           h->info.charsetFamily == U_CHARSET_FAMILY && memcmp(h->info.dataFormat, "QjsP", 4) == 0 && h->info.formatVersion[0] == 1;
}

U_CFUNC void udata_checkCommonData(UDataMemory *udm, UErrorCode *err) {
    if (U_FAILURE(*err)) return;
    if (udm == nullptr || udm->pHeader == nullptr || !isPack(udm->pHeader)) {
        *err = U_INVALID_FORMAT_ERROR;
        if (udm != nullptr) udata_close(udm);
        return;
    }
    const Toc *toc = reinterpret_cast<const Toc *>(reinterpret_cast<const char *>(udm->pHeader) + udata_getHeaderSize(udm->pHeader));
    {
        // ICU asks for the same package again and again.
        std::lock_guard<std::mutex> guard(lock);
        Package *p = packages;
        while (p < packages + 2 && p->toc != nullptr && p->toc != toc) p++;
        if (p == packages + 2) {
            *err = U_INVALID_STATE_ERROR;
            return;
        }
        if (p->toc == nullptr) {
            p->unpacked = new (std::nothrow) std::atomic<uint8_t *>[toc->blocks]();
            if (p->unpacked == nullptr) {
                *err = U_MEMORY_ALLOCATION_ERROR;
                return;
            }
            p->toc = toc;
        }
    }
    udm->vFuncs = &packFuncs;
    udm->toc = toc;
}

// --- for the module --------------------------------------------------------

bool qjs_icu_is_pack(const void *data, size_t size) {
    return size >= sizeof(DataHeader) && isPack(static_cast<const DataHeader *>(data));
}

bool qjs_icu_has(const void *pack, const char *item) {
    const DataHeader *h = static_cast<const DataHeader *>(pack);
    return find(reinterpret_cast<const Toc *>(static_cast<const char *>(pack) + udata_getHeaderSize(h)), item) != nullptr;
}

size_t qjs_icu_unpacked_size() {
    std::lock_guard<std::mutex> guard(lock);
    size_t n = 0;
    for (const Package &p : packages)
        for (uint32_t i = 0; p.toc != nullptr && i < p.toc->blocks; i++)
            if (p.unpacked[i].load(std::memory_order_relaxed) != nullptr) n += at<Block>(p.toc, p.toc->blocksAt)[i].size;
    return n;
}
