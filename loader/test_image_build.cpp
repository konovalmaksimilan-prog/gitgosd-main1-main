// g++ -std=c++20 -Wall -Wextra -Werror -o /tmp/test_image_build test_image_build.cpp
#include "image_build.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static int g_failed = 0;

static void expect(bool cond, const char* name) {
    if (!cond) {
        std::fprintf(stderr, "FAIL %s\n", name);
        ++g_failed;
    }
}

// Reloc bytes live in the copied headers (RVA 0x100). The code section is at RVA 0x1000.
static std::vector<std::uint8_t> tiny_pe(bool with_reloc, std::uint16_t reloc_type) {
    constexpr std::uint32_t kLfanew = 0x80;
    constexpr std::uint32_t kOpt = 240;
    constexpr std::uint32_t kImage = 0x2000;
    constexpr std::uint32_t kHeaders = 0x200;
    constexpr std::uint32_t kSectionVa = 0x1000;
    constexpr std::uint32_t kRelocVa = 0x100;
    std::vector<std::uint8_t> raw(0x400, 0);
    raw[0] = 'M';
    raw[1] = 'Z';
    pe::w32(raw.data() + pe::kDosLfanew, kLfanew);
    pe::w32(raw.data() + kLfanew, 0x00004550);
    std::uint8_t* fh = raw.data() + kLfanew + 4;
    fh[0] = 0x64;
    fh[1] = 0x86;
    fh[2] = 1;
    fh[16] = static_cast<std::uint8_t>(kOpt);
    fh[17] = static_cast<std::uint8_t>(kOpt >> 8);
    std::uint8_t* opt = raw.data() + kLfanew + 4 + 20;
    opt[0] = 0x0B;
    opt[1] = 0x02;
    pe::w32(opt + 16, kSectionVa);
    pe::w64(opt + 24, 0x0000000180000000ull);
    pe::w32(opt + 56, kImage);
    pe::w32(opt + 60, kHeaders);
    pe::w32(opt + 108, 16);
    // Slot 5 is basereloc. 112 is the PE offset of the first directory, written as a number
    // so this test does not pass just because it reused the reader's constant.
    pe::w32(opt + 112 + 5 * 8, with_reloc ? kRelocVa : 0);
    pe::w32(opt + 112 + 5 * 8 + 4, with_reloc ? 12 : 0);
    std::uint8_t* sec = opt + kOpt;
    pe::w32(sec + 8, 8);
    pe::w32(sec + 12, kSectionVa);
    pe::w32(sec + 16, 0x200);
    pe::w32(sec + 20, 0x200);
    pe::w32(sec + 36, 0x60000020);
    raw[0x200] = 0x11;
    raw[0x201] = 0x22;
    raw[0x202] = 0x33;
    raw[0x203] = 0x44;
    raw[0x204] = 0x55;
    raw[0x205] = 0x66;
    raw[0x206] = 0x77;
    raw[0x207] = 0x88;
    raw[0x208] = 0xCC;
    if (with_reloc) {
        pe::w32(raw.data() + kRelocVa, kSectionVa);
        pe::w32(raw.data() + kRelocVa + 4, 12);
        const std::uint16_t entry = static_cast<std::uint16_t>((reloc_type << 12) | 0);
        std::memcpy(raw.data() + kRelocVa + 8, &entry, 2);
    }
    return raw;
}

int main() {
    static_assert(pe::kOptImageBase == 24);
    static_assert(pe::kOptSizeOfImage == 56);
    static_assert(pe::kOptNumberOfRva == 108);
    static_assert(pe::kOptDataDir == 112);
    static_assert(pe::kFileHeaderSize == 20);
    static_assert(pe::kSectionSize == 40);

    std::string error;
    pe::Layout layout;
    const auto raw = tiny_pe(true, pe::kRelocDir64);
    expect(pe::layout_pe(raw.data(), raw.size(), layout, error), "layout");
    expect(error.empty(), "layout error empty");
    expect(layout.preferred == 0x0000000180000000ull, "preferred");
    expect(layout.image.size() == 0x2000, "image size");
    expect(layout.image[0x1000] == 0x11 && layout.image[0x1007] == 0x88, "section bytes");
    expect(layout.image[0x1008] == 0, "virtual size cuts file padding");
    pe::w64(layout.image.data() + 0x1000, 0x0000000180001000ull);
    expect(pe::apply_relocs(layout, 0x00000001A0000000ull, error), "reloc");
    expect(pe::r64(layout.image.data() + 0x1000) == 0x00000001A0001000ull, "dir64 delta");

    pe::Layout same;
    const auto raw_same = tiny_pe(false, 0);
    expect(pe::layout_pe(raw_same.data(), raw_same.size(), same, error), "layout no reloc");
    expect(pe::apply_relocs(same, same.preferred, error), "delta 0 without reloc directory");
    expect(!pe::apply_relocs(same, same.preferred + 0x10000, error), "missing reloc is an error");

    pe::Layout bad;
    const auto raw_bad = tiny_pe(true, 3);
    expect(pe::layout_pe(raw_bad.data(), raw_bad.size(), bad, error), "layout highlow");
    expect(!pe::apply_relocs(bad, bad.preferred + 0x10000, error), "highlow rejected");
    expect(error.find("DIR64") != std::string::npos, "highlow message");

    pe::Layout cut;
    const auto raw_cut = tiny_pe(true, pe::kRelocDir64);
    expect(pe::layout_pe(raw_cut.data(), raw_cut.size(), cut, error), "layout oob");
    pe::w32(cut.image.data() + 0x100, 0x1FFC);
    expect(!pe::apply_relocs(cut, cut.preferred + 0x10000, error), "oob reloc rejected");

    if (g_failed) {
        std::fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    std::puts("ok");
    return 0;
}
