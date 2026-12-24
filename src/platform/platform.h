// SPDX-License-Identifier: GPL-3.0-or-later
// What the Linux and Switch builds need from the host. Windows code stays where it was.
#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace psii::platform {
// Saves and settings. Throws when no usable location exists.
std::filesystem::path data_directory();
// Where the built-in file browser opens when there is nothing better.
std::filesystem::path home_directory();
// The translation shipped with this build, or empty.
std::filesystem::path bundled_pack();
bool brazilian_portuguese();
// Thread CPU time in 100 ns units, like the Windows counter it replaces.
std::uint64_t thread_cpu();
// Strict decoding. Empty on malformed input.
std::u32string decode_utf8(std::string_view);
// Keep a busy thread off the core of the instruction loop. Only the Switch needs it.
#ifdef __SWITCH__
void place_thread(int core);
#else
inline void place_thread(int) {}
#endif
// One-time setup before anything else runs.
void start();
void stop();
}
