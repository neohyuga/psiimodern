// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdexcept>
#include <string>
#define CHECK(expr) do { \
    if (!(expr)) throw std::runtime_error(std::string(__FILE__) + ":" + std::to_string(__LINE__) + \
                                         ": " #expr); \
} while (false)

#include <cstdlib>
#include <filesystem>
#include <string>
// An optional private input, named by an environment variable.
inline const wchar_t* test_env(const wchar_t* name) {
#ifdef _WIN32
    return _wgetenv(name);
#else
    const char* found=std::getenv(std::filesystem::path(name).string().c_str());
    if(!found) return nullptr;
    static std::wstring kept[8];
    static unsigned next=0;
    auto& value=kept[next++%8];
    value=std::filesystem::path(found).wstring();
    return value.c_str();
#endif
}
