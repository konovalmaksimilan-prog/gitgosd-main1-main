#pragma once

// Builds a mapped PE image and applies base relocations.
// No Windows headers: the offsets below are the PE/COFF ones from the Microsoft
// PE32+ specification, and test_image_build.cpp checks them from the other side.

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace pe {

inline constexpr std::uint32_t kDosLfanew = 0x3C;
inline constexpr std::uint32_t kFileHeaderSize = 20;
inline constexpr std::uint32_t kOptMagic = 0;
inline constexpr std::uint32_t kOptEntry = 16;
inline constexpr std::uint32_t kOptImageBase = 24;
inline constexpr std::uint32_t kOptSizeOfImage = 56;
inline constexpr std::uint32_t kOptSizeOfHeaders = 60;
inline constexpr std::uint32_t kOptNumberOfRva = 108;
inline constexpr std::uint32_t kOptDataDir = 112;
inline constexpr std::uint32_t kSectionSize = 40;
inline constexpr std::uint32_t kSectionVirtualSize = 8;
inline constexpr std::uint32_t kSectionVirtualAddress = 12;
inline constexpr std::uint32_t kSectionRawSize = 16;
inline constexpr std::uint32_t kSectionRawPointer = 20;
inline constexpr std::uint32_t kSectionCharacteristics = 36;

inline constexpr std::uint32_t kDirImport = 1;
inline constexpr std::uint32_t kDirException = 3;
inline constexpr std::uint32_t kDirBasereloc = 5;
inline constexpr std::uint32_t kDirTls = 9;
inline constexpr std::uint32_t kDirLoadConfig = 10;
inline constexpr std::uint32_t kDirDelay = 13;

inline constexpr std::uint16_t kRelocAbsolute = 0;
inline constexpr std::uint16_t kRelocDir64 = 10;

inline constexpr std::uint32_t kMaxImage = 64u * 1024u * 1024u;

struct Section {
    std::uint32_t va = 0;
    std::uint32_t virtual_size = 0;
    std::uint32_t raw = 0;
    std::uint32_t raw_size = 0;
    std::uint32_t characteristics = 0;
};

struct Layout {
    std::vector<std::uint8_t> image;
    std::uint64_t preferred = 0;
    std::uint32_t entry_rva = 0;
    std::uint32_t headers = 0;
    std::uint32_t import_rva = 0, import_size = 0;
    std::uint32_t delay_rva = 0, delay_size = 0;
    std::uint32_t exception_rva = 0, exception_size = 0;
    std::uint32_t tls_rva = 0, tls_size = 0;
    std::uint32_t config_rva = 0, config_size = 0;
    std::vector<Section> sections;
};

inline std::uint16_t r16(const std::uint8_t* p) {
    std::uint16_t v = 0;
    std::memcpy(&v, p, 2);
    return v;
}
inline std::uint32_t r32(const std::uint8_t* p) {
    std::uint32_t v = 0;
    std::memcpy(&v, p, 4);
    return v;
}
inline std::uint64_t r64(const std::uint8_t* p) {
    std::uint64_t v = 0;
    std::memcpy(&v, p, 8);
    return v;
}
inline void w32(std::uint8_t* p, std::uint32_t v) { std::memcpy(p, &v, 4); }
inline void w64(std::uint8_t* p, std::uint64_t v) { std::memcpy(p, &v, 8); }

inline bool dir(const std::uint8_t* opt, std::uint32_t count, std::uint32_t index, std::uint32_t& rva, std::uint32_t& size) {
    rva = 0;
    size = 0;
    if (index >= count)
        return false;
    const std::uint8_t* e = opt + kOptDataDir + index * 8;
    rva = r32(e);
    size = r32(e + 4);
    return rva != 0 && size != 0;
}

inline bool layout_pe(const std::uint8_t* raw, std::size_t n, Layout& out, std::string& error) {
    out = {};
    if (raw == nullptr || n < 0x100 || n > kMaxImage) {
        error = "module size is not a PE file";
        return false;
    }
    if (r16(raw) != 0x5A4D) {
        error = "module has no MZ header";
        return false;
    }
    const std::uint32_t lfanew = r32(raw + kDosLfanew);
    if (lfanew < 0x40 || lfanew > n || n - lfanew < 4 + kFileHeaderSize + kOptNumberOfRva + 4) {
        error = "module e_lfanew is outside the file";
        return false;
    }
    if (r32(raw + lfanew) != 0x00004550) {
        error = "module has no PE signature";
        return false;
    }
    const std::uint8_t* fh = raw + lfanew + 4;
    if (r16(fh) != 0x8664) {
        error = "module is not AMD64";
        return false;
    }
    const std::uint16_t nsec = r16(fh + 2);
    const std::uint16_t opt_size = r16(fh + 16);
    if (nsec == 0 || nsec > 96) {
        error = "module section count is not usable";
        return false;
    }
    if (opt_size < kOptDataDir + 8) {
        error = "module optional header is too small";
        return false;
    }
    const std::size_t opt_at = static_cast<std::size_t>(lfanew) + 4 + kFileHeaderSize;
    const std::size_t sec_at = opt_at + opt_size;
    if (opt_at > n || sec_at > n || n - sec_at < static_cast<std::size_t>(nsec) * kSectionSize) {
        error = "module section table is outside the file";
        return false;
    }
    const std::uint8_t* opt = raw + opt_at;
    if (r16(opt + kOptMagic) != 0x20B) {
        error = "module is not PE32+";
        return false;
    }
    const std::uint32_t image_size = r32(opt + kOptSizeOfImage);
    const std::uint32_t headers = r32(opt + kOptSizeOfHeaders);
    if (image_size < headers || image_size > kMaxImage || headers > n || headers > image_size) {
        error = "module SizeOfImage is not usable";
        return false;
    }
    out.preferred = r64(opt + kOptImageBase);
    out.entry_rva = r32(opt + kOptEntry);
    out.headers = headers;
    if (out.entry_rva == 0 || out.entry_rva >= image_size) {
        error = "module has no entry point inside the image";
        return false;
    }
    const std::uint32_t ndir = r32(opt + kOptNumberOfRva);
    dir(opt, ndir, kDirImport, out.import_rva, out.import_size);
    dir(opt, ndir, kDirDelay, out.delay_rva, out.delay_size);
    dir(opt, ndir, kDirException, out.exception_rva, out.exception_size);
    dir(opt, ndir, kDirTls, out.tls_rva, out.tls_size);
    dir(opt, ndir, kDirLoadConfig, out.config_rva, out.config_size);
    std::uint32_t reloc_rva = 0, reloc_size = 0;
    dir(opt, ndir, kDirBasereloc, reloc_rva, reloc_size);

    out.image.assign(image_size, 0);
    std::memcpy(out.image.data(), raw, headers);

    const std::uint8_t* sec = raw + sec_at;
    for (std::uint16_t i = 0; i < nsec; ++i) {
        const std::uint8_t* s = sec + static_cast<std::size_t>(i) * kSectionSize;
        Section section;
        section.virtual_size = r32(s + kSectionVirtualSize);
        section.va = r32(s + kSectionVirtualAddress);
        section.raw_size = r32(s + kSectionRawSize);
        section.raw = r32(s + kSectionRawPointer);
        section.characteristics = r32(s + kSectionCharacteristics);
        if (section.va > image_size) {
            error = "a section VA is outside SizeOfImage";
            return false;
        }
        std::uint32_t copy = section.raw_size;
        if (section.virtual_size != 0 && section.virtual_size < copy)
            copy = section.virtual_size;
        if (copy != 0) {
            if (section.raw > n || copy > n - section.raw || copy > image_size - section.va) {
                error = "a section's raw bytes do not fit";
                return false;
            }
            std::memcpy(out.image.data() + section.va, raw + section.raw, copy);
        }
        out.sections.push_back(section);
    }

    // Stash the reloc range in the unused raw/raw_size of a synthetic way: keep it on the
    // image only. The caller applies relocations via apply_relocs, which reads the directory
    // again from the copied headers. Nothing else is stored.
    (void)reloc_rva;
    (void)reloc_size;
    return true;
}

inline bool reloc_range(const Layout& image, std::uint32_t& rva, std::uint32_t& size, std::string& error) {
    rva = 0;
    size = 0;
    if (image.headers < kDosLfanew + 4)
        return false;
    const std::uint32_t lfanew = r32(image.image.data() + kDosLfanew);
    const std::size_t opt_at = static_cast<std::size_t>(lfanew) + 4 + kFileHeaderSize;
    if (opt_at + kOptDataDir + 8 > image.image.size()) {
        error = "mapped headers do not contain the data directories";
        return false;
    }
    const std::uint8_t* opt = image.image.data() + opt_at;
    const std::uint32_t ndir = r32(opt + kOptNumberOfRva);
    if (!dir(opt, ndir, kDirBasereloc, rva, size))
        return true;
    if (rva > image.image.size() || size > image.image.size() - rva) {
        error = "relocation directory is outside the image";
        return false;
    }
    return true;
}

// On failure the buffer may already contain earlier relocations of this call.
// The caller drops the buffer.
inline bool apply_relocs(Layout& image, std::uint64_t new_base, std::string& error) {
    std::uint32_t rva = 0, size = 0;
    if (!reloc_range(image, rva, size, error))
        return false;
    const std::uint64_t delta_u = new_base - image.preferred;
    if (rva == 0 || size == 0) {
        if (delta_u != 0) {
            error = "module has no relocations and its preferred base was not free";
            return false;
        }
        return true;
    }
    std::size_t consumed = 0;
    while (consumed + 8 <= size) {
        const std::uint8_t* block = image.image.data() + rva + consumed;
        const std::uint32_t page = r32(block);
        const std::uint32_t bytes = r32(block + 4);
        if (bytes < 8 || bytes > size - consumed || (bytes & 1u) != 0) {
            error = "relocation block size is not usable";
            return false;
        }
        const std::uint32_t count = (bytes - 8) / 2;
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::uint16_t entry = r16(block + 8 + i * 2);
            const std::uint16_t type = entry >> 12;
            const std::uint16_t off = entry & 0x0FFF;
            if (type == kRelocAbsolute)
                continue;
            if (type != kRelocDir64) {
                error = "relocation type " + std::to_string(type) + " is not DIR64";
                return false;
            }
            const std::uint64_t at = static_cast<std::uint64_t>(page) + off;
            if (at > image.image.size() || image.image.size() - at < 8) {
                error = "a DIR64 relocation points outside the image";
                return false;
            }
            w64(image.image.data() + at, r64(image.image.data() + at) + delta_u);
        }
        consumed += bytes;
    }
    for (std::size_t i = consumed; i < size; ++i) {
        if (image.image[rva + i] != 0) {
            error = "relocation directory was not consumed";
            return false;
        }
    }
    return true;
}

} // namespace pe
