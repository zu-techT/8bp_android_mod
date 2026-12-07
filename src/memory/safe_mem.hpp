#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>

namespace bp::mem {

struct ModuleInfo {
    uintptr_t base = 0;
    size_t size = 0;
};

inline std::optional<ModuleInfo> find_module(std::string_view module_name) {
    FILE* f = std::fopen("/proc/self/maps", "r");
    if (!f) return std::nullopt;

    ModuleInfo info{};
    char line[512];
    while (std::fgets(line, sizeof(line), f)) {
        bool match = (std::strstr(line, module_name.data()) != nullptr) ||
                     (std::strstr(line, "/data/data/com.miniclip.eightballpool/") != nullptr &&
                      std::strstr(line, "(deleted)") != nullptr);
        if (match) {
            uintptr_t start = 0;
            uintptr_t end = 0;
            if (std::sscanf(line, "%lx-%lx", &start, &end) == 2) {
                if (info.base == 0) info.base = start;
                if (end > info.base) info.size = end - info.base;
            }
        }
    }
    std::fclose(f);

    if (info.base == 0 || info.size == 0) return std::nullopt;
    return info;
}

inline bool is_plausible_ptr(uintptr_t ptr) {
    return ptr > 0x10000 && ptr < 0x0000FFFFFFFFFFFFULL;
}

template <typename T>
inline std::optional<T> read_safe(uintptr_t addr) {
    if (!is_plausible_ptr(addr)) return std::nullopt;
    T val{};
    std::memcpy(&val, reinterpret_cast<const void*>(addr), sizeof(T));
    return val;
}

template <typename T>
inline bool write_safe(uintptr_t addr, const T& val) {
    if (!is_plausible_ptr(addr)) return false;
    std::memcpy(reinterpret_cast<void*>(addr), &val, sizeof(T));
    return true;
}

} // namespace bp::mem
