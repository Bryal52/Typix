// An empty ICU data library in place of the 32 MB one. Qt from Homebrew is linked against ICU, but
// Typix uses none of what the tables are for (sorting by language, exotic encodings): month and day
// names, letter case and UTF-8 are Qt's own. The same as ICU's stubdata, which exists for this.
#include <stdint.h>

#define JOIN2(a, b, c) a##b##c
#define JOIN(a, b, c) JOIN2(a, b, c)

__attribute__((visibility("default"), aligned(16))) const struct {
    uint16_t headerSize;
    uint8_t magic1, magic2;
    uint16_t infoSize, reserved;
    uint8_t bigEndian, charset, charSize, reserved2;
    uint8_t format[4], formatVersion[4], dataVersion[4];
    char padding[8];
    uint32_t count, reserved3;
    int32_t entries[4];
} JOIN(icudt, ICU_VERSION, _dat) = {32, 0xda, 0x27, 20, 0, 0, 0, 2, 0, {'T', 'o', 'C', 'P'}, {1, 0, 0, 0}, {0}, {0}, 0, 0, {0}};
