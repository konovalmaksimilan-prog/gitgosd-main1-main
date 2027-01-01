#define _CRT_RAND_S
#define NOMINMAX

#include "manual_map.h"

#include "image_build.h"

#include <Windows.h>
#include <TlHelp32.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

// The module is built in this process and written into cs2.exe.
// No file is created. LoadLibrary is not used on the module itself.
//
// TLS uses the Windows x64 TEB/PEB fields, the same on Windows 10 2004 and
// Windows 11 24H2 (Vergilius):
//   TEB.ThreadLocalStoragePointer  0x58
//   TEB.ProcessEnvironmentBlock     0x60
//   TEB.TlsSlots[64]                0x1480
//   TEB.TlsExpansionSlots           0x1780
//   PEB.TlsBitmap                   0x78
// The compiler reads TLS through TEB.ThreadLocalStoragePointer (gs:[0x58]),
// not through TlsExpansionSlots. An index from TlsAlloc at 64 or above is
// stored in a freshly allocated vector so the inline 64 slots stay intact.
// Threads the game creates later do not receive the template.

namespace {

constexpr std::uint64_t kMarker = 0x31504F485052414Cull; // "LARPHOP1"
constexpr std::uint64_t kUserMax = 0x00007FFFFFFFFFFFull;
constexpr std::uint32_t kTlsDirMin = 24;
constexpr std::uint64_t kDefaultCookie = 0x00002B992DDFA232ull;
constexpr std::uint64_t kOrdinalFlag = 0x8000000000000000ull;

// call rax with three args, store the 64-bit return at param+32. objdump-checked.
constexpr std::uint8_t kCallStub[] = {
    0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xCB, 0x48, 0x8B, 0x03, 0x48, 0x8B, 0x4B, 0x08, 0x48,
    0x8B, 0x53, 0x10, 0x4C, 0x8B, 0x43, 0x18, 0xFF, 0xD0, 0x48, 0x89, 0x43, 0x20, 0x48, 0x83, 0xC4,
    0x20, 0x5B, 0x31, 0xC0, 0xC3};
static_assert(sizeof(kCallStub) == 37, "call stub");

// param: index, block, callbacks, entry, base, status, VirtualAlloc.
// status 10 while the vector is built, 11 after the slot is published,
// 12 inside the module entry, 1 ok, 2 no TLS pointer, 3 no entry, 0 entry returned 0.
constexpr std::uint8_t kInitStub[] = {
    0x53, 0x41, 0x54, 0x41, 0x55, 0x56, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xCB, 0x48, 0x8B, 0x03,
    0x48, 0x83, 0xF8, 0xFF, 0x0F, 0x84, 0x78, 0x00, 0x00, 0x00, 0x65, 0x4C, 0x8B, 0x2C, 0x25, 0x58,
    0x00, 0x00, 0x00, 0x4D, 0x85, 0xED, 0x0F, 0x84, 0xC0, 0x00, 0x00, 0x00, 0x48, 0xC7, 0x43, 0x28,
    0x0A, 0x00, 0x00, 0x00, 0x48, 0x83, 0xF8, 0x40, 0x72, 0x4C, 0xFC, 0x31, 0xC9, 0x48, 0x8B, 0x13,
    0x48, 0xFF, 0xC2, 0x48, 0xC1, 0xE2, 0x03, 0x41, 0xB8, 0x00, 0x30, 0x00, 0x00, 0x41, 0xB9, 0x04,
    0x00, 0x00, 0x00, 0xFF, 0x53, 0x30, 0x48, 0x85, 0xC0, 0x0F, 0x84, 0x8D, 0x00, 0x00, 0x00, 0x49,
    0x89, 0xC4, 0x48, 0x89, 0xC7, 0x4C, 0x89, 0xEE, 0xB9, 0x40, 0x00, 0x00, 0x00, 0xF3, 0x48, 0xA5,
    0x48, 0x8B, 0x03, 0x48, 0x8B, 0x53, 0x08, 0x49, 0x89, 0x14, 0xC4, 0x65, 0x4C, 0x89, 0x24, 0x25,
    0x58, 0x00, 0x00, 0x00, 0xEB, 0x0C, 0x48, 0x8B, 0x0B, 0x48, 0x8B, 0x53, 0x08, 0x49, 0x89, 0x54,
    0xCD, 0x00, 0x48, 0xC7, 0x43, 0x28, 0x0B, 0x00, 0x00, 0x00, 0x48, 0x8B, 0x73, 0x10, 0x48, 0x85,
    0xF6, 0x74, 0x1C, 0x48, 0x8B, 0x06, 0x48, 0x85, 0xC0, 0x74, 0x14, 0x48, 0x8B, 0x4B, 0x20, 0xBA,
    0x01, 0x00, 0x00, 0x00, 0x45, 0x31, 0xC0, 0xFF, 0xD0, 0x48, 0x83, 0xC6, 0x08, 0xEB, 0xE4, 0x48,
    0xC7, 0x43, 0x28, 0x0C, 0x00, 0x00, 0x00, 0x48, 0x8B, 0x43, 0x18, 0x48, 0x85, 0xC0, 0x74, 0x26,
    0x48, 0x8B, 0x4B, 0x20, 0xBA, 0x01, 0x00, 0x00, 0x00, 0x45, 0x31, 0xC0, 0xFF, 0xD0, 0x85, 0xC0,
    0x74, 0x1E, 0x48, 0xC7, 0x43, 0x28, 0x01, 0x00, 0x00, 0x00, 0xEB, 0x1C, 0x48, 0xC7, 0x43, 0x28,
    0x02, 0x00, 0x00, 0x00, 0xEB, 0x12, 0x48, 0xC7, 0x43, 0x28, 0x03, 0x00, 0x00, 0x00, 0xEB, 0x08,
    0x48, 0xC7, 0x43, 0x28, 0x00, 0x00, 0x00, 0x00, 0x48, 0x83, 0xC4, 0x28, 0x5E, 0x41, 0x5D, 0x41,
    0x5C, 0x5B, 0x31, 0xC0, 0xC3};
static_assert(sizeof(kInitStub) == 277, "init stub");

// Catches an access violation on the init thread only and turns it into ExitThread,
// so a fault inside the module does not take the game down. tid is at +0x68, ExitThread at +0x70.
constexpr std::uint8_t kVehStub[] = {
    0x65, 0x48, 0x8B, 0x04, 0x25, 0x48, 0x00, 0x00, 0x00, 0x48, 0x3B, 0x05, 0x58, 0x00, 0x00, 0x00,
    0x75, 0x4D, 0x48, 0x8B, 0x01, 0x44, 0x8B, 0x00, 0x41, 0x81, 0xF8, 0x05, 0x00, 0x00, 0xC0, 0x74,
    0x09, 0x41, 0x81, 0xF8, 0x09, 0x04, 0x00, 0xC0, 0x75, 0x35, 0x48, 0x8B, 0x51, 0x08, 0x48, 0x8B,
    0x05, 0x3B, 0x00, 0x00, 0x00, 0x48, 0x89, 0x82, 0xF8, 0x00, 0x00, 0x00, 0x4C, 0x89, 0x82, 0x80,
    0x00, 0x00, 0x00, 0x48, 0x8B, 0x82, 0x98, 0x00, 0x00, 0x00, 0x48, 0x83, 0xE0, 0xF0, 0x48, 0x83,
    0xE8, 0x28, 0x48, 0x89, 0x82, 0x98, 0x00, 0x00, 0x00, 0xB8, 0xFF, 0xFF, 0xFF, 0xFF, 0xC3, 0x31,
    0xC0, 0xC3, 0x66, 0x0F, 0x1F, 0x44, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
static_assert(sizeof(kVehStub) == 120, "veh stub");
constexpr std::size_t kVehTid = 0x68;
constexpr std::size_t kVehExit = 0x70;

constexpr std::uint8_t kCfgStub[] = {0xC3, 0xCC, 0xCC, 0xCC, 0xFF, 0xE0};

struct Pending {
    std::string dll;
    std::uint32_t iat = 0;
    std::uint32_t slot = 0;
    std::vector<std::uint64_t> thunks;
};

struct ThreadBasic {
    long exit_status;
    long pad;
    std::uint64_t teb;
    std::uint64_t unique_process;
    std::uint64_t unique_thread;
    std::uint64_t affinity;
    long priority;
    long base_priority;
};
static_assert(sizeof(ThreadBasic) == 48, "THREAD_BASIC_INFORMATION x64");
static_assert(offsetof(ThreadBasic, teb) == 8, "teb offset");

using NtQueryInformationThreadFn = long(__stdcall*)(void*, unsigned long, void*, unsigned long, unsigned long*);

std::wstring norm_name(std::wstring name) {
    for (wchar_t& c : name) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    if (name.size() < 4 || name.compare(name.size() - 4, 4, L".dll") != 0)
        name += L".dll";
    return name;
}

std::wstring widen(const std::string& name) {
    std::wstring out;
    out.reserve(name.size());
    for (unsigned char c : name)
        out.push_back(c);
    return out;
}

bool bare_dll(const std::string& name) {
    if (name.empty() || name.size() > 200)
        return false;
    for (unsigned char c : name) {
        if (c < 0x20 || c == '\\' || c == '/' || c == ':')
            return false;
    }
    return true;
}

bool local_cstr(const std::vector<std::uint8_t>& img, std::uint32_t rva, std::string& out) {
    out.clear();
    if (rva >= img.size())
        return false;
    for (std::size_t i = rva; i < img.size() && out.size() < 256; ++i) {
        const char c = static_cast<char>(img[i]);
        if (c == 0)
            return !out.empty();
        out.push_back(c);
    }
    return false;
}

bool range_copied(const pe::Layout& image, std::uint32_t rva, std::uint32_t size) {
    if (size == 0)
        return true;
    if (rva > image.image.size() || size > image.image.size() - rva)
        return false;
    auto byte_ok = [&](std::uint32_t at) {
        if (at < image.headers)
            return true;
        for (const pe::Section& section : image.sections) {
            std::uint32_t n = section.raw_size;
            if (section.virtual_size != 0 && section.virtual_size < n)
                n = section.virtual_size;
            if (n != 0 && at >= section.va && at - section.va < n)
                return true;
        }
        return false;
    };
    return byte_ok(rva) && byte_ok(rva + size - 1);
}

class Mapper {
public:
    explicit Mapper(ManualMapResult& result) : result(result) {}

    bool fail(const std::string& text) {
        result.ok = false;
        result.error = text;
        result.lines.push_back(text);
        return false;
    }
    void note(const std::string& text) { result.lines.push_back(text); }

    bool read_remote(std::uint64_t addr, void* dst, std::size_t n) {
        if (addr == 0 || n == 0)
            return false;
        std::size_t got = 0;
        while (got < n) {
            SIZE_T chunk = 0;
            const SIZE_T ask = static_cast<SIZE_T>(std::min<std::size_t>(n - got, 1u << 20));
            if (!ReadProcessMemory(process, reinterpret_cast<void*>(addr + got), static_cast<std::uint8_t*>(dst) + got, ask, &chunk) ||
                chunk != ask)
                return false;
            got += ask;
        }
        return true;
    }

    bool write_remote(std::uint64_t addr, const void* src, std::size_t n) {
        if (addr == 0 || n == 0)
            return false;
        std::size_t put = 0;
        while (put < n) {
            SIZE_T chunk = 0;
            const SIZE_T ask = static_cast<SIZE_T>(std::min<std::size_t>(n - put, 1u << 20));
            if (!WriteProcessMemory(process, reinterpret_cast<void*>(addr + put), static_cast<const std::uint8_t*>(src) + put, ask, &chunk) ||
                chunk != ask)
                return false;
            put += ask;
        }
        return true;
    }

    void* alloc(std::size_t n, unsigned long protect) {
        return VirtualAllocEx(process, nullptr, n, MEM_COMMIT | MEM_RESERVE, protect);
    }

    void release(void* p) {
        if (p)
            VirtualFreeEx(process, p, 0, MEM_RELEASE);
    }

    bool snapshot(std::map<std::wstring, std::uint64_t>& mods) {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, pid);
        if (snap == INVALID_HANDLE_VALUE)
            return false;
        MODULEENTRY32W entry{};
        entry.dwSize = sizeof(entry);
        if (Module32FirstW(snap, &entry)) {
            do {
                mods[norm_name(entry.szModule)] = reinterpret_cast<std::uint64_t>(entry.modBaseAddr);
            } while (Module32NextW(snap, &entry));
        }
        CloseHandle(snap);
        return !mods.empty();
    }

    bool already() {
        std::uint64_t addr = 0;
        for (int guard = 0; guard < 200000; ++guard) {
            MEMORY_BASIC_INFORMATION info{};
            if (VirtualQueryEx(process, reinterpret_cast<void*>(addr), &info, sizeof(info)) != sizeof(info))
                break;
            const auto base = reinterpret_cast<std::uint64_t>(info.BaseAddress);
            if (base > kUserMax)
                break;
            const unsigned long prot = info.Protect & 0xFFu;
            const bool readable = info.State == MEM_COMMIT && info.Type == MEM_PRIVATE && (info.Protect & PAGE_GUARD) == 0 &&
                                  (prot == PAGE_READONLY || prot == PAGE_READWRITE || prot == PAGE_EXECUTE_READ || prot == PAGE_EXECUTE_READWRITE ||
                                   prot == PAGE_WRITECOPY || prot == PAGE_EXECUTE_WRITECOPY);
            if (readable && info.RegionSize >= 0x48) {
                std::uint16_t mz = 0;
                std::uint64_t mark = 0;
                if (read_remote(base, &mz, 2) && mz == 0x5A4D && read_remote(base + 0x40, &mark, 8) && mark == kMarker)
                    return true;
            }
            const auto next = base + info.RegionSize;
            if (next <= base)
                break;
            addr = next;
        }
        return false;
    }

    bool allow_target(void* page) {
        using SetCfgFn = int(__stdcall*)(void*, void*, std::size_t, unsigned long, void*);
        auto set_cfg = reinterpret_cast<SetCfgFn>(GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "SetProcessValidCallTargets"));
        if (!set_cfg)
            set_cfg = reinterpret_cast<SetCfgFn>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessValidCallTargets"));
        if (!set_cfg)
            return false;
        struct Info {
            std::uint64_t offset;
            std::uint64_t flags;
        } info{0, 1};
        return set_cfg(process, page, 0x1000, 1, &info) != 0;
    }

    bool prepare_stub() {
        stub = alloc(0x1000, PAGE_READWRITE);
        param = alloc(0x1000, PAGE_READWRITE);
        if (!stub || !param)
            return fail("could not allocate the remote stub");
        if (!write_remote(reinterpret_cast<std::uint64_t>(stub), kCallStub, sizeof(kCallStub)))
            return fail("could not write the remote stub");
        unsigned long old = 0;
        if (!VirtualProtectEx(process, stub, 0x1000, PAGE_EXECUTE_READ, &old))
            return fail("could not make the stub executable " + std::to_string(GetLastError()));
        allow_target(stub);
        return true;
    }

    bool remote_call(std::uint64_t fn, std::uint64_t a1, std::uint64_t a2, std::uint64_t a3, std::uint64_t& out) {
        out = 0;
        if (poisoned)
            return fail("a previous remote call is still running");
        struct Block {
            std::uint64_t fn, a1, a2, a3, result;
        } block{fn, a1, a2, a3, 0};
        const auto remote = reinterpret_cast<std::uint64_t>(param);
        if (!write_remote(remote, &block, sizeof(block)))
            return fail("could not write the remote call arguments");
        HANDLE thread = CreateRemoteThread(process, nullptr, 0, reinterpret_cast<LPTHREAD_START_ROUTINE>(stub), param, 0, nullptr);
        if (!thread)
            return fail("CreateRemoteThread failed " + std::to_string(GetLastError()));
        const unsigned long wait = WaitForSingleObject(thread, 20000);
        unsigned long code = 0;
        GetExitCodeThread(thread, &code);
        CloseHandle(thread);
        if (wait != WAIT_OBJECT_0) {
            poisoned = true;
            return fail("remote call did not return");
        }
        if (code != 0)
            return fail("remote call faulted " + std::to_string(code));
        if (!read_remote(remote + 32, &out, 8))
            return fail("could not read the remote call result");
        return true;
    }

    bool rewrite_stub(const std::uint8_t* bytes, std::size_t n) {
        unsigned long old = 0;
        if (!VirtualProtectEx(process, stub, 0x1000, PAGE_READWRITE, &old))
            return fail("could not rewrite the stub " + std::to_string(GetLastError()));
        if (!write_remote(reinterpret_cast<std::uint64_t>(stub), bytes, n))
            return fail("could not write the init stub");
        if (!VirtualProtectEx(process, stub, 0x1000, PAGE_EXECUTE_READ, &old))
            return fail("could not protect the init stub");
        allow_target(stub);
        return true;
    }

    void* fresh_code(const std::uint8_t* bytes, std::size_t n) {
        void* page = alloc(0x1000, PAGE_READWRITE);
        if (!page || !write_remote(reinterpret_cast<std::uint64_t>(page), bytes, n))
            return nullptr;
        unsigned long old = 0;
        if (!VirtualProtectEx(process, page, 0x1000, PAGE_EXECUTE_READ, &old))
            return nullptr;
        allow_target(page);
        return page;
    }

    std::uint64_t module_base(const std::string& name) {
        const auto it = mods.find(norm_name(widen(name)));
        return it == mods.end() ? 0 : it->second;
    }

    struct ModExp {
        std::uint32_t exp_rva = 0;
        std::uint32_t exp_size = 0;
        std::uint32_t ordinal_base = 0;
        std::vector<std::uint32_t> funcs;
        std::map<std::string, std::uint32_t> by_name;
    };
    std::map<std::uint64_t, ModExp> exp_cache;

    bool load_exports(std::uint64_t module, const ModExp*& out) {
        const auto found = exp_cache.find(module);
        if (found != exp_cache.end()) {
            out = &found->second;
            return true;
        }
        std::uint8_t hdr[0x1000]{};
        if (!read_remote(module, hdr, sizeof(hdr)) || pe::r16(hdr) != 0x5A4D)
            return fail("a dependency header could not be read");
        const std::uint32_t lfanew = pe::r32(hdr + pe::kDosLfanew);
        if (lfanew > 0x800 || lfanew + 4 + pe::kFileHeaderSize + pe::kOptDataDir + 16 > sizeof(hdr))
            return fail("a dependency header is not a normal PE");
        const std::uint8_t* opt = hdr + lfanew + 4 + pe::kFileHeaderSize;
        if (pe::r16(opt) != 0x20B)
            return fail("a dependency is not PE32+");
        const std::uint32_t ndir = pe::r32(opt + pe::kOptNumberOfRva);
        ModExp mod;
        if (!pe::dir(opt, ndir, 0, mod.exp_rva, mod.exp_size))
            return fail("a dependency has no export directory");
        std::uint8_t exp[40]{};
        if (mod.exp_size < 40 || !read_remote(module + mod.exp_rva, exp, 40))
            return fail("a dependency export directory could not be read");
        mod.ordinal_base = pe::r32(exp + 16);
        const std::uint32_t nfunc = pe::r32(exp + 20);
        const std::uint32_t nnames = pe::r32(exp + 24);
        const std::uint32_t funcs = pe::r32(exp + 28);
        const std::uint32_t names = pe::r32(exp + 32);
        const std::uint32_t ords = pe::r32(exp + 36);
        if (nfunc == 0 || nfunc > 200000 || nnames > 200000)
            return fail("a dependency export directory is not usable");
        mod.funcs.resize(nfunc);
        if (!read_remote(module + funcs, mod.funcs.data(), mod.funcs.size() * 4))
            return fail("could not read an export address table");
        std::vector<std::uint32_t> name_rvas(nnames);
        std::vector<std::uint16_t> name_ords(nnames);
        if (nnames != 0) {
            if (!read_remote(module + names, name_rvas.data(), name_rvas.size() * 4) ||
                !read_remote(module + ords, name_ords.data(), name_ords.size() * 2))
                return fail("could not read an export name table");
        }
        for (std::uint32_t i = 0; i < nnames; ++i) {
            if (name_ords[i] >= nfunc)
                return fail("an export ordinal index is outside the function table");
            char buf[256]{};
            if (!read_remote(module + name_rvas[i], buf, sizeof(buf) - 1))
                continue;
            buf[255] = 0;
            mod.by_name.emplace(buf, name_ords[i]);
        }
        out = &exp_cache.emplace(module, std::move(mod)).first->second;
        return true;
    }

    bool resolve_export(std::uint64_t module, const std::string& name, bool by_ordinal, std::uint32_t ordinal, std::uint64_t& addr, int depth) {
        addr = 0;
        if (depth > 8)
            return fail("export forwarder is too deep");
        const std::string key = std::to_string(module) + "!" + (by_ordinal ? "#" + std::to_string(ordinal) : name);
        const auto cached = resolved.find(key);
        if (cached != resolved.end()) {
            addr = cached->second;
            return addr != 0;
        }
        const ModExp* mod = nullptr;
        if (!load_exports(module, mod))
            return false;
        std::uint32_t index = 0;
        if (by_ordinal) {
            if (ordinal < mod->ordinal_base || ordinal - mod->ordinal_base >= mod->funcs.size())
                return false;
            index = ordinal - mod->ordinal_base;
        } else {
            const auto it = mod->by_name.find(name);
            if (it == mod->by_name.end())
                return false;
            index = it->second;
        }
        const std::uint32_t rva = mod->funcs[index];
        if (rva == 0)
            return false;
        if (rva >= mod->exp_rva && rva < mod->exp_rva + mod->exp_size) {
            char fwd[256]{};
            if (!read_remote(module + rva, fwd, sizeof(fwd) - 1))
                return fail("could not read an export forwarder");
            fwd[255] = 0;
            const std::string forward = fwd;
            const auto dot = forward.find('.');
            if (dot == std::string::npos || dot == 0 || dot + 1 >= forward.size())
                return fail("export forwarder is not DLL.Name");
            const std::string dll = forward.substr(0, dot);
            const std::string rest = forward.substr(dot + 1);
            if (!bare_dll(dll))
                return fail("export forwarder dll name is not a bare name");
            const std::uint64_t next = module_base(dll);
            if (next == 0)
                return fail("export forwarder target is not loaded: " + dll);
            bool next_ordinal = false;
            std::uint32_t next_ord = 0;
            std::string next_name = rest;
            if (!rest.empty() && rest[0] == '#') {
                next_ordinal = true;
                next_ord = static_cast<std::uint32_t>(std::strtoul(rest.c_str() + 1, nullptr, 10));
                next_name.clear();
            }
            if (!resolve_export(next, next_name, next_ordinal, next_ord, addr, depth + 1) || addr == 0)
                return false;
            resolved[key] = addr;
            return true;
        }
        addr = module + rva;
        resolved[key] = addr;
        return true;
    }

    bool ensure_dll(const std::string& name, std::uint64_t& base) {
        base = module_base(name);
        if (base != 0)
            return true;
        if (!bare_dll(name))
            return fail("import dll name is not a bare name: " + name);
        if (load_library == 0)
            return fail("LoadLibraryA was not resolved, cannot load " + name);
        char remote_name[256]{};
        std::memcpy(remote_name, name.c_str(), name.size());
        const auto slot = reinterpret_cast<std::uint64_t>(param) + 256;
        if (!write_remote(slot, remote_name, name.size() + 1))
            return fail("could not write a dll name into the process");
        std::uint64_t loaded = 0;
        if (!remote_call(load_library, slot, 0, 0, loaded))
            return false;
        if (loaded == 0)
            return fail("LoadLibrary failed for " + name);
        std::uint16_t mz = 0;
        if (!read_remote(loaded, &mz, 2) || mz != 0x5A4D)
            return fail("LoadLibrary returned a base that is not a PE: " + name);
        mods[norm_name(widen(name))] = loaded;
        base = loaded;
        note("loaded dependency " + name);
        return true;
    }

    bool collect_thunks(std::uint32_t rva, std::vector<std::uint64_t>& thunks) {
        thunks.clear();
        while (thunks.size() <= 10000) {
            if (rva > layout->image.size() || layout->image.size() - rva < 8)
                return fail("an import thunk is outside the image");
            const std::uint64_t thunk = pe::r64(layout->image.data() + rva);
            if (thunk == 0)
                return true;
            thunks.push_back(thunk);
            rva += 8;
        }
        return fail("an import list is longer than 10000");
    }

    bool collect() {
        if (layout->import_rva != 0) {
            if (!range_copied(*layout, layout->import_rva, layout->import_size))
                return fail("import directory is not in a copied section");
            std::uint32_t at = layout->import_rva;
            const std::uint32_t end = layout->import_rva + layout->import_size;
            while (at + 20 <= end) {
                const std::uint32_t oft = pe::r32(layout->image.data() + at);
                const std::uint32_t name_rva = pe::r32(layout->image.data() + at + 12);
                const std::uint32_t first = pe::r32(layout->image.data() + at + 16);
                if (name_rva == 0 && first == 0)
                    break;
                Pending item;
                if (!local_cstr(layout->image, name_rva, item.dll) || !bare_dll(item.dll))
                    return fail("an import dll name is not usable");
                item.iat = first;
                if (!collect_thunks(oft != 0 ? oft : first, item.thunks))
                    return false;
                pending.push_back(std::move(item));
                at += 20;
            }
        }
        if (layout->delay_rva != 0) {
            if (!range_copied(*layout, layout->delay_rva, layout->delay_size))
                return fail("delay-import directory is not in a copied section");
            std::uint32_t at = layout->delay_rva;
            const std::uint32_t end = layout->delay_rva + layout->delay_size;
            while (at + 32 <= end) {
                const std::uint32_t attr = pe::r32(layout->image.data() + at);
                const std::uint32_t name_rva = pe::r32(layout->image.data() + at + 4);
                if (name_rva == 0)
                    break;
                if ((attr & 1u) == 0)
                    return fail("delay import is not stored as RVAs");
                Pending item;
                if (!local_cstr(layout->image, name_rva, item.dll) || !bare_dll(item.dll))
                    return fail("a delay-import dll name is not usable");
                item.slot = pe::r32(layout->image.data() + at + 8);
                item.iat = pe::r32(layout->image.data() + at + 12);
                const std::uint32_t names = pe::r32(layout->image.data() + at + 16);
                if (!collect_thunks(names != 0 ? names : item.iat, item.thunks))
                    return false;
                pending.push_back(std::move(item));
                at += 32;
            }
        }
        return true;
    }

    bool try_direct_export(std::uint64_t module, const std::string& name, std::uint64_t& addr) {
        addr = 0;
        if (module == 0)
            return false;
        const ModExp* mod = nullptr;
        if (!load_exports(module, mod) || mod == nullptr)
            return false;
        const auto it = mod->by_name.find(name);
        if (it == mod->by_name.end())
            return false;
        const std::uint32_t rva = mod->funcs[it->second];
        if (rva == 0 || (rva >= mod->exp_rva && rva < mod->exp_rva + mod->exp_size))
            return false;
        addr = module + rva;
        return true;
    }

    bool resolve_with_loader(std::uint64_t module, const std::string& name, bool by_ordinal, std::uint32_t ordinal, std::uint64_t& addr) {
        addr = 0;
        if (get_proc == 0) {
            const std::uint64_t kernelbase = module_base("kernelbase.dll");
            if (!try_direct_export(kernelbase, "GetProcAddress", get_proc))
                get_proc = 0;
            if (get_proc == 0) {
                result.error.clear();
                const std::uint64_t kernel32 = module_base("kernel32.dll");
                if (kernel32 == 0 || !resolve_export(kernel32, "GetProcAddress", false, 0, get_proc, 0) || get_proc == 0)
                    return result.error.empty() ? fail("GetProcAddress was not found") : false;
            }
        }
        std::uint64_t name_remote = ordinal;
        if (!by_ordinal) {
            if (name.size() >= 240)
                return fail("import name is too long: " + name);
            char buf[256]{};
            std::memcpy(buf, name.c_str(), name.size());
            name_remote = reinterpret_cast<std::uint64_t>(param) + 512;
            if (!write_remote(name_remote, buf, name.size() + 1))
                return fail("could not write an import name");
        }
        if (!remote_call(get_proc, module, name_remote, 0, addr))
            return false;
        return addr != 0;
    }

    bool patch_imports() {
        for (Pending& item : pending) {
            std::uint64_t base = 0;
            if (!ensure_dll(item.dll, base))
                return false;
            for (std::size_t i = 0; i < item.thunks.size(); ++i) {
                const std::uint64_t thunk = item.thunks[i];
                const bool by_ordinal = (thunk & kOrdinalFlag) != 0;
                std::string name;
                std::uint32_t ordinal = 0;
                if (by_ordinal) {
                    ordinal = static_cast<std::uint32_t>(thunk & 0xFFFFu);
                } else {
                    const auto hint = static_cast<std::uint32_t>(thunk);
                    if (hint > layout->image.size() || layout->image.size() - hint < 3)
                        return fail("an import name is outside the image");
                    if (!local_cstr(layout->image, hint + 2, name))
                        return fail("an import name is not a string");
                }
                std::uint64_t addr = 0;
                const std::string label = by_ordinal ? "#" + std::to_string(ordinal) : name;
                if (!resolve_with_loader(base, name, by_ordinal, ordinal, addr) || addr == 0) {
                    if (result.error.empty())
                        return fail("import not found: " + item.dll + "!" + label);
                    return false;
                }
                const std::uint32_t slot = item.iat + static_cast<std::uint32_t>(i) * 8;
                if (slot > layout->image.size() || layout->image.size() - slot < 8)
                    return fail("an import address slot is outside the image");
                pe::w64(layout->image.data() + slot, addr);
            }
            if (item.slot != 0) {
                if (item.slot > layout->image.size() || layout->image.size() - item.slot < 8)
                    return fail("a delay-import module slot is outside the image");
                pe::w64(layout->image.data() + item.slot, base);
            }
        }
        note("imports resolved: " + std::to_string(pending.size()) + " libraries");
        return true;
    }

    bool patch_cookie_and_cfg(std::uint64_t base) {
        if (layout->config_rva == 0)
            return true;
        if (!range_copied(*layout, layout->config_rva, std::min<std::uint32_t>(layout->config_size, 64)))
            return fail("load config is not in a copied section");
        IMAGE_LOAD_CONFIG_DIRECTORY64 cfg{};
        const std::uint32_t n = std::min<std::uint32_t>(layout->config_size, static_cast<std::uint32_t>(sizeof(cfg)));
        if (n < sizeof(std::uint32_t))
            return true;
        std::memcpy(&cfg, layout->image.data() + layout->config_rva, n);
        const std::uint32_t use = std::min<std::uint32_t>(n, cfg.Size == 0 ? n : cfg.Size);
        auto inside = [&](std::uint64_t va, std::uint32_t& rva) {
            if (va < base || va - base > layout->image.size() || layout->image.size() - (va - base) < 8)
                return false;
            rva = static_cast<std::uint32_t>(va - base);
            return true;
        };
        if (use >= offsetof(IMAGE_LOAD_CONFIG_DIRECTORY64, SecurityCookie) + 8 && cfg.SecurityCookie != 0) {
            std::uint32_t rva = 0;
            if (!inside(cfg.SecurityCookie, rva))
                return fail("security cookie is outside the image");
            unsigned int a = 0, b = 0;
            if (rand_s(&a) != 0 || rand_s(&b) != 0)
                return fail("rand_s failed");
            std::uint64_t cookie = (static_cast<std::uint64_t>(a) | (static_cast<std::uint64_t>(b) << 32)) & 0x0000FFFFFFFFFFFFull;
            if (cookie == 0 || cookie == kDefaultCookie)
                cookie ^= 0xA5A5A5A5ull;
            pe::w64(layout->image.data() + rva, cookie);
            note("security cookie set");
        }
        const bool have_check = use >= offsetof(IMAGE_LOAD_CONFIG_DIRECTORY64, GuardCFCheckFunctionPointer) + 8;
        const bool have_dispatch = use >= offsetof(IMAGE_LOAD_CONFIG_DIRECTORY64, GuardCFDispatchFunctionPointer) + 8;
        const bool have_flags = use >= offsetof(IMAGE_LOAD_CONFIG_DIRECTORY64, GuardFlags) + 4;
        const bool instrumented = have_flags && (cfg.GuardFlags & IMAGE_GUARD_CF_INSTRUMENTED) != 0;
        if (!have_check && !have_dispatch)
            return true;
        if (instrumented && have_check && cfg.GuardCFCheckFunctionPointer == 0)
            return fail("CFG is on and the check pointer is empty");
        if (cfg.GuardCFCheckFunctionPointer == 0 && cfg.GuardCFDispatchFunctionPointer == 0)
            return true;
        cfg_page = alloc(0x1000, PAGE_READWRITE);
        if (!cfg_page)
            return fail("could not allocate the CFG stub");
        if (!write_remote(reinterpret_cast<std::uint64_t>(cfg_page), kCfgStub, sizeof(kCfgStub)))
            return fail("could not write the CFG stub");
        unsigned long old = 0;
        if (!VirtualProtectEx(process, cfg_page, 0x1000, PAGE_EXECUTE_READ, &old))
            return fail("could not protect the CFG stub");
        const std::uint64_t check = reinterpret_cast<std::uint64_t>(cfg_page);
        const std::uint64_t dispatch = check + 4;
        if (cfg.GuardCFCheckFunctionPointer != 0) {
            std::uint32_t rva = 0;
            if (!inside(cfg.GuardCFCheckFunctionPointer, rva))
                return fail("CFG check pointer is outside the image");
            pe::w64(layout->image.data() + rva, check);
        }
        if (have_dispatch && cfg.GuardCFDispatchFunctionPointer != 0) {
            std::uint32_t rva = 0;
            if (!inside(cfg.GuardCFDispatchFunctionPointer, rva))
                return fail("CFG dispatch pointer is outside the image");
            pe::w64(layout->image.data() + rva, dispatch);
        }
        note("CFG checks point at a local ret / jmp rax");
        return true;
    }

    bool protect_image(std::uint64_t base) {
        auto cover = [&](std::uint32_t va, std::uint32_t span, unsigned long prot) {
            if (span == 0)
                return true;
            if ((va & 0xFFF) != 0)
                return fail("a section is not page aligned");
            if (va >= layout->image.size())
                return true;
            if (span > layout->image.size() - va)
                span = static_cast<std::uint32_t>(layout->image.size() - va);
            unsigned long old = 0;
            if (!VirtualProtectEx(process, reinterpret_cast<void*>(base + va), span, prot, &old))
                return fail("VirtualProtectEx failed " + std::to_string(GetLastError()));
            return true;
        };
        std::uint32_t header_end = layout->image.size() > 0x1000 ? 0x1000 : static_cast<std::uint32_t>(layout->image.size());
        for (const pe::Section& section : layout->sections) {
            if (section.va != 0 && section.va < header_end)
                header_end = section.va;
        }
        if (!cover(0, header_end, PAGE_READONLY))
            return false;
        for (const pe::Section& section : layout->sections) {
            std::uint32_t span = section.virtual_size != 0 ? section.virtual_size : section.raw_size;
            const bool exec = (section.characteristics & 0x20000000u) != 0;
            const bool read = (section.characteristics & 0x40000000u) != 0;
            const bool write = (section.characteristics & 0x80000000u) != 0;
            unsigned long prot = PAGE_NOACCESS;
            if (exec && write)
                prot = PAGE_EXECUTE_READWRITE;
            else if (exec)
                prot = PAGE_EXECUTE_READ;
            else if (write)
                prot = PAGE_READWRITE;
            else if (read)
                prot = PAGE_READONLY;
            if (!cover(section.va, span, prot))
                return false;
        }
        return true;
    }

    bool tls_bitmap(std::uint64_t teb, std::uint32_t& bits) {
        std::uint64_t peb = 0;
        if (!read_remote(teb + 0x60, &peb, 8) || peb == 0)
            return false;
        std::uint64_t bitmap = 0;
        if (!read_remote(peb + 0x78, &bitmap, 8) || bitmap == 0)
            return false;
        return read_remote(bitmap, &bits, 4) && bits > 0 && bits <= 8192;
    }

    bool publish_tls(std::uint64_t teb, std::uint32_t index, std::uint64_t block) {
        std::uint64_t slots = 0;
        if (!read_remote(teb + 0x58, &slots, 8) || slots == 0)
            return false;
        std::uint32_t count = 64;
        if (slots != teb + 0x1480) {
            std::uint32_t bits = 0;
            if (!tls_bitmap(teb, bits))
                return false;
            count = bits <= 64 ? 64 : bits;
            if (count > 1024)
                return false;
        }
        if (index < count)
            return write_remote(slots + static_cast<std::uint64_t>(index) * 8, &block, 8);
        if (index >= 1024)
            return false;
        const std::uint32_t new_count = count > index + 1 ? count : index + 1;
        void* grown = alloc(static_cast<std::size_t>(new_count) * 8, PAGE_READWRITE);
        if (!grown)
            return false;
        std::vector<std::uint64_t> copy(count);
        if (!read_remote(slots, copy.data(), copy.size() * 8) ||
            !write_remote(reinterpret_cast<std::uint64_t>(grown), copy.data(), copy.size() * 8))
            return false;
        const std::uint64_t grown_addr = reinterpret_cast<std::uint64_t>(grown);
        if (!write_remote(grown_addr + static_cast<std::uint64_t>(index) * 8, &block, 8))
            return false;
        return write_remote(teb + 0x58, &grown_addr, 8);
    }

    bool map_tls(std::uint64_t base, std::uint64_t& index_out, std::uint64_t& init_block, std::uint64_t& callbacks) {
        index_out = ~0ull;
        init_block = 0;
        callbacks = 0;
        if (layout->tls_rva == 0)
            return true;
        if (layout->tls_size < kTlsDirMin || !range_copied(*layout, layout->tls_rva, std::min(layout->tls_size, kTlsDirMin)))
            return fail("TLS directory is not usable");
        std::uint8_t tls[40]{};
        const std::uint32_t n = std::min<std::uint32_t>(layout->tls_size, 40);
        std::memcpy(tls, layout->image.data() + layout->tls_rva, n);
        const std::uint64_t start = pe::r64(tls);
        const std::uint64_t end = pe::r64(tls + 8);
        const std::uint64_t index_va = pe::r64(tls + 16);
        const std::uint64_t cbs = n >= 32 ? pe::r64(tls + 24) : 0;
        const std::uint32_t zerofill = n >= 36 ? pe::r32(tls + 32) : 0;
        if (end < start)
            return fail("TLS template ends before it starts");
        const std::uint64_t data_n = end - start;
        if (data_n > (1u << 20) || zerofill > (1u << 20) || data_n + zerofill > (1u << 20))
            return fail("TLS template is larger than 1 MB");
        const bool need_data = data_n != 0 || zerofill != 0;
        if (!need_data && cbs == 0 && index_va == 0)
            return true;
        if (need_data && index_va == 0)
            return fail("TLS data has no index slot");
        if (need_data && (start < base || end > base + layout->image.size()))
            return fail("TLS template is outside the image");
        if (index_va != 0) {
            if (index_va < base || index_va - base > layout->image.size() || layout->image.size() - (index_va - base) < 4)
                return fail("TLS index is outside the image");
        }
        if (cbs != 0) {
            if (cbs < base || cbs >= base + layout->image.size())
                return fail("TLS callbacks are outside the image");
            const std::uint32_t cb_rva = static_cast<std::uint32_t>(cbs - base);
            for (int i = 0; i < 64; ++i) {
                if (cb_rva + static_cast<std::uint32_t>(i + 1) * 8 > layout->image.size())
                    return fail("TLS callback list is outside the image");
                const std::uint64_t fn = pe::r64(layout->image.data() + cb_rva + i * 8);
                if (fn == 0)
                    break;
                if (fn < base || fn >= base + layout->image.size())
                    return fail("a TLS callback is outside the image");
                if (i == 63)
                    return fail("TLS callback list is longer than 64");
            }
            callbacks = cbs;
        }
        if (layout->tls_rva != 0)
            note("TLS will be registered by ntdll");
        return true;
    }

    std::uint64_t find_ldrp_tls() {
        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        if (!ntdll)
            return 0;
        auto base = reinterpret_cast<const std::uint8_t*>(ntdll);
        auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != 0x5A4D)
            return 0;
        auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
        auto section = IMAGE_FIRST_SECTION(nt);
        const std::uint8_t* text = nullptr;
        std::size_t text_n = 0;
        for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
            if (std::memcmp(section[i].Name, ".text", 5) == 0) {
                text = base + section[i].VirtualAddress;
                text_n = section[i].Misc.VirtualSize;
                break;
            }
        }
        if (!text || text_n < 64)
            return 0;
        for (std::size_t i = 0; i + 40 < text_n; ++i) {
            if (text[i] != 0x44 || text[i + 1] != 0x8D || text[i + 3] != 0x09)
                continue;
            for (int gap = 5; gap <= 24; ++gap) {
                const std::size_t at = i + 4 + static_cast<std::size_t>(gap);
                if (at + 7 >= text_n)
                    break;
                if (text[at] != 0xB2 || text[at + 1] != 0x01 || text[at + 2] != 0x48 || text[at + 3] != 0x8B || text[at + 5] != 0x30 || text[at + 6] != 0xE8)
                    continue;
                const std::uint8_t* hit = text + i;
                if (hit < text + 3)
                    break;
                const std::uint8_t* from = hit - 0x400 < text ? text : hit - 0x400;
                const std::uint8_t* pad = nullptr;
                for (const std::uint8_t* q = hit - 3; q >= from; --q) {
                    if (q[0] == 0xCC && q[1] == 0xCC && q[2] == 0xCC) {
                        pad = q;
                        break;
                    }
                    if (q == from)
                        break;
                }
                if (!pad)
                    break;
                const std::uint8_t* fn = pad;
                while (*fn == 0xCC)
                    ++fn;
                const unsigned char op = *fn;
                if (op != 0x40 && op != 0x48 && op != 0x4C && op != 0x55 && op != 0x53 && op != 0x56 && op != 0x41 && op != 0x44 && op != 0x45)
                    break;
                return reinterpret_cast<std::uint64_t>(fn);
            }
        }
        return 0;
    }

    bool native_tls(std::uint64_t base) {
        if (layout->tls_rva == 0)
            return true;
        const std::uint64_t local = find_ldrp_tls();
        if (local == 0)
            return fail("ntdll TLS setup was not found, the module was not started");
        const auto local_base = reinterpret_cast<std::uint64_t>(GetModuleHandleW(L"ntdll.dll"));
        const auto remote_ntdll = mods.find(L"ntdll.dll");
        if (remote_ntdll == mods.end() || remote_ntdll->second == 0 || local < local_base || local - local_base > 0x300000)
            return fail("ntdll TLS setup is outside the module");
        const std::uint64_t remote_fn = remote_ntdll->second + (local - local_base);
        void* entry = alloc(0x200, PAGE_READWRITE);
        if (!entry)
            return fail("could not allocate the TLS entry");
        std::uint8_t raw[0x200]{};
        const std::uint32_t image_size = static_cast<std::uint32_t>(layout->image.size());
        std::memcpy(raw + 0x30, &base, 8);
        std::memcpy(raw + 0x40, &image_size, 4);
        if (!write_remote(reinterpret_cast<std::uint64_t>(entry), raw, sizeof(raw)))
            return fail("could not write the TLS entry");
        std::uint64_t status = 0;
        if (!remote_call(remote_fn, reinterpret_cast<std::uint64_t>(entry), 1, 0, status))
            return false;
        if (static_cast<std::int32_t>(status) < 0)
            return fail("ntdll TLS setup returned " + std::to_string(static_cast<unsigned long>(static_cast<std::uint32_t>(status))));
        std::uint32_t index = 0xFFFFFFFFu;
        std::uint8_t dir[24]{};
        std::memcpy(dir, layout->image.data() + layout->tls_rva, std::min<std::uint32_t>(layout->tls_size, 24));
        const std::uint64_t index_va = pe::r64(dir + 16);
        if (index_va != 0 && read_remote(index_va, &index, 4))
            note("ntdll assigned TLS index " + std::to_string(index));
        else
            note("ntdll TLS setup finished");
        return true;
    }

    void free_tls() {
        for (void* block : tls_blocks)
            release(block);
        tls_blocks.clear();
    }

    bool run() {
        process = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ, FALSE, pid);
        if (!process)
            return fail("OpenProcess failed " + std::to_string(GetLastError()));
        BOOL wow = FALSE;
        if (IsWow64Process(process, &wow) && wow)
            return fail("target is a 32-bit process");
        if (already()) {
            result.ok = true;
            result.already = true;
            note("module is already in the game");
            return true;
        }
        if (!pe::layout_pe(bytes->data(), bytes->size(), built, result.error)) {
            result.lines.push_back(result.error);
            return false;
        }
        layout = &built;
        if (layout->exception_rva != 0 && (layout->exception_size % 12) != 0)
            return fail("exception directory size is not a multiple of 12");
        if (!snapshot(mods))
            return fail("could not list modules in the game " + std::to_string(GetLastError()));
        const std::uint64_t kernel32 = module_base("kernel32.dll");
        const std::uint64_t ntdll = module_base("ntdll.dll");
        if (kernel32 == 0 || ntdll == 0)
            return fail("kernel32 or ntdll is not in the game");
        if (!prepare_stub())
            return false;
        std::uint64_t ignored = 0;
        if (!resolve_export(kernel32, "LoadLibraryA", false, 0, load_library, 0) || load_library == 0)
            return result.error.empty() ? fail("LoadLibraryA was not found") : false;
        if (!resolve_export(kernel32, "TlsAlloc", false, 0, tls_alloc, 0))
            return result.error.empty() ? fail("TlsAlloc was not found") : false;
        if (!resolve_export(kernel32, "TlsFree", false, 0, tls_free, 0))
            tls_free = 0;
        result.error.clear();
        std::uint64_t rtl = 0;
        if (layout->exception_rva != 0) {
            if (!resolve_export(ntdll, "RtlAddFunctionTable", false, 0, rtl, 0) || rtl == 0)
                return result.error.empty() ? fail("RtlAddFunctionTable was not found") : false;
        }
        if (!collect())
            return false;
        void* image = nullptr;
        if ((built.preferred & 0xFFFFu) == 0)
            image = VirtualAllocEx(process, reinterpret_cast<void*>(built.preferred), built.image.size(), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!image)
            image = alloc(built.image.size(), PAGE_READWRITE);
        if (!image)
            return fail("could not allocate the image " + std::to_string(GetLastError()));
        image_remote = image;
        const auto base = reinterpret_cast<std::uint64_t>(image);
        if (!pe::apply_relocs(built, base, result.error)) {
            result.lines.push_back(result.error);
            return false;
        }
        note("image base " + std::to_string(base));
        if (!patch_imports())
            return false;
        if (!patch_cookie_and_cfg(base))
            return false;
        HMODULE local_ntdll = GetModuleHandleW(L"ntdll.dll");
        nt_query = local_ntdll ? reinterpret_cast<NtQueryInformationThreadFn>(GetProcAddress(local_ntdll, "NtQueryInformationThread")) : nullptr;
        if (built.tls_rva != 0 && nt_query == nullptr)
            return fail("NtQueryInformationThread was not found");
        std::uint64_t tls_index = ~0ull;
        std::uint64_t init_block = 0;
        std::uint64_t callbacks = 0;
        if (!map_tls(base, tls_index, init_block, callbacks))
            return false;
        if (!write_remote(base, built.image.data(), built.image.size()))
            return fail("could not write the image");
        if (!native_tls(base))
            return false;
        if (!protect_image(base))
            return false;
        std::uint64_t virtual_alloc = 0;
        if (tls_index != ~0ull && tls_index >= 64) {
            if (!resolve_export(kernel32, "VirtualAlloc", false, 0, virtual_alloc, 0) || virtual_alloc == 0)
                return result.error.empty() ? fail("VirtualAlloc was not found") : false;
        }
        void* guard = nullptr;
        std::uint64_t guard_tid = 0;
        std::uint64_t add_veh = 0;
        std::uint64_t exit_thread = 0;
        if (resolve_export(kernel32, "AddVectoredExceptionHandler", false, 0, add_veh, 0) && add_veh != 0 &&
            resolve_export(kernel32, "ExitThread", false, 0, exit_thread, 0) && exit_thread != 0) {
            result.error.clear();
            guard = alloc(0x1000, PAGE_READWRITE);
            if (guard) {
                std::vector<std::uint8_t> blob(kVehStub, kVehStub + sizeof(kVehStub));
                std::memcpy(blob.data() + kVehExit, &exit_thread, 8);
                unsigned long old = 0;
                std::uint64_t installed = 0;
                if (!write_remote(reinterpret_cast<std::uint64_t>(guard), blob.data(), blob.size()) ||
                    !VirtualProtectEx(process, guard, 0x1000, PAGE_EXECUTE_READ, &old) ||
                    !allow_target(guard) ||
                    !remote_call(add_veh, 1, reinterpret_cast<std::uint64_t>(guard), 0, installed) || installed == 0) {
                    result.error.clear();
                    release(guard);
                    guard = nullptr;
                    note("crash guard skipped");
                } else {
                    guard_tid = reinterpret_cast<std::uint64_t>(guard) + kVehTid;
                    note("crash guard installed");
                }
            }
        } else {
            result.error.clear();
        }
        void* init_code = fresh_code(kInitStub, sizeof(kInitStub));
        if (!init_code)
            return fail("could not write the init stub");
        note("init stub ready");
        struct Init {
            std::uint64_t index;
            std::uint64_t block;
            std::uint64_t callbacks;
            std::uint64_t entry;
            std::uint64_t base;
            std::uint64_t status;
            std::uint64_t alloc;
        } init{tls_index, init_block, callbacks, base + built.entry_rva, base, 0, virtual_alloc};
        void* args_page = alloc(0x1000, PAGE_READWRITE);
        struct Bridge {
            std::uint64_t fn;
            std::uint64_t a1;
            std::uint64_t a2;
            std::uint64_t a3;
            std::uint64_t result;
        } bridge{reinterpret_cast<std::uint64_t>(init_code), reinterpret_cast<std::uint64_t>(args_page), 0, 0, 0};
        if (!args_page || !write_remote(reinterpret_cast<std::uint64_t>(args_page), &init, sizeof(init)) ||
            !write_remote(reinterpret_cast<std::uint64_t>(param), &bridge, sizeof(bridge)))
            return fail("could not write the init arguments");
        unsigned long tid = 0;
        HANDLE thread = CreateRemoteThread(process, nullptr, 0, reinterpret_cast<LPTHREAD_START_ROUTINE>(stub), param,
            guard ? CREATE_SUSPENDED : 0, &tid);
        if (!thread)
            return fail("could not start the module " + std::to_string(GetLastError()));
        if (guard) {
            const std::uint64_t wide = tid != 0 ? tid : GetThreadId(thread);
            if (wide == 0 || !write_remote(guard_tid, &wide, 8))
                note("crash guard was not armed");
            ResumeThread(thread);
        }
        const unsigned long wait = WaitForSingleObject(thread, 20000);
        unsigned long code = 0;
        GetExitCodeThread(thread, &code);
        CloseHandle(thread);
        if (guard_tid) {
            const std::uint64_t zero = 0;
            write_remote(guard_tid, &zero, 8);
        }
        std::uint64_t status = 0;
        read_remote(reinterpret_cast<std::uint64_t>(args_page) + 40, &status, 8);
        if (wait != WAIT_OBJECT_0) {
            poisoned = true;
            keep_image = true;
            return fail("module entry did not return; restart the game before trying again");
        }
        if (code != 0) {
            keep_image = true;
            const char* where = "before the module stub ran";
            if (status == 10)
                where = "while building the TLS vector";
            else if (status == 11)
                where = "inside a TLS callback";
            else if (status == 12)
                where = "inside the module entry";
            return fail("module entry faulted " + std::to_string(code) + " " + where + "; restart the game before trying again");
        }
        if (status == 2 || status == 3)
            return fail(status == 2 ? "the init thread has no TLS array" : "the module entry is missing");
        if (status != 1) {
            keep_image = true;
            return fail("module entry returned 0; restart the game before trying again");
        }
        keep_image = true;
        if (rtl != 0) {
            if (!range_copied(built, built.exception_rva, built.exception_size))
                return fail("exception directory is not in a copied section");
            const std::uint64_t count = built.exception_size / 12;
            if (!remote_call(rtl, base + built.exception_rva, count, base, ignored) || ignored == 0)
                return fail("RtlAddFunctionTable returned 0");
            note("exception table registered, " + std::to_string(count) + " entries");
        }
        unsigned long old = 0;
        if (VirtualProtectEx(process, image, 0x1000, PAGE_READWRITE, &old)) {
            write_remote(base + 0x40, &kMarker, 8);
            VirtualProtectEx(process, image, 0x1000, old, &old);
        }
        keep_image = true;
        result.ok = true;
        note("module is in the game, no file was written");
        return true;
    }

    ~Mapper() {
        if (!built.image.empty())
            SecureZeroMemory(built.image.data(), built.image.size());
        if (!process)
            return;
        if (!keep_image && !tls_live && !poisoned && held_tls != 0xFFFFFFFFu && tls_free != 0 && stub && param) {
            unsigned long old = 0;
            if (VirtualProtectEx(process, stub, 0x1000, PAGE_READWRITE, &old)) {
                write_remote(reinterpret_cast<std::uint64_t>(stub), kCallStub, sizeof(kCallStub));
                VirtualProtectEx(process, stub, 0x1000, PAGE_EXECUTE_READ, &old);
                struct Block {
                    std::uint64_t fn, a1, a2, a3, result;
                } block{tls_free, held_tls, 0, 0, 0};
                if (write_remote(reinterpret_cast<std::uint64_t>(param), &block, sizeof(block))) {
                    HANDLE thread = CreateRemoteThread(process, nullptr, 0, reinterpret_cast<LPTHREAD_START_ROUTINE>(stub), param, 0, nullptr);
                    if (thread) {
                        WaitForSingleObject(thread, 5000);
                        CloseHandle(thread);
                    }
                }
            }
        }
        if (!keep_image && !tls_live)
            free_tls();
        if (!keep_image) {
            release(image_remote);
            release(cfg_page);
        }
        if (!poisoned) {
            release(stub);
            release(param);
        }
        CloseHandle(process);
    }

    ManualMapResult& result;
    HANDLE process = nullptr;
    unsigned long pid = 0;
    const std::vector<std::uint8_t>* bytes = nullptr;
    pe::Layout built;
    pe::Layout* layout = nullptr;
    std::map<std::wstring, std::uint64_t> mods;
    std::map<std::string, std::uint64_t> resolved;
    std::vector<Pending> pending;
    std::vector<void*> tls_blocks;
    void* stub = nullptr;
    void* param = nullptr;
    void* image_remote = nullptr;
    void* cfg_page = nullptr;
    bool poisoned = false;
    bool keep_image = false;
    bool tls_live = false;
    std::uint64_t load_library = 0;
    std::uint64_t get_proc = 0;
    std::uint64_t tls_alloc = 0;
    std::uint64_t tls_free = 0;
    std::uint32_t held_tls = 0xFFFFFFFFu;
    NtQueryInformationThreadFn nt_query = nullptr;
};

} // namespace

ManualMapResult manual_map_module(std::uint32_t pid, const std::vector<std::uint8_t>& bytes) {
    ManualMapResult result;
    Mapper mapper(result);
    mapper.pid = pid;
    mapper.bytes = &bytes;
    mapper.run();
    return result;
}
