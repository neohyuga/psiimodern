// SPDX-License-Identifier: GPL-3.0-or-later
// Dialogs for hosts where the system has none to offer.
#pragma once
#include "app/r4.h"
#include "app/windows.h"
#include <filesystem>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace psii::app {
// Ask a question in the game window. Returns the chosen index, or -1 when
// the player backs out. Without choices there is a single button to close it.
int ask_in_window(SDL_Window*,SDL_Renderer*,const Artwork&,const std::string& text,
                  std::span<const std::string> choices,bool portuguese);
// Pick a file. An empty path means the player backed out.
std::filesystem::path browse_in_window(SDL_Window*,SDL_Renderer*,const Artwork&,const std::string& title,
                                       std::filesystem::path folder,
                                       std::initializer_list<std::string_view> extensions,bool portuguese);
#if !defined(_WIN32) && !defined(__SWITCH__)
// The desktop's own dialog, through zenity or kdialog. Nothing at all when
// neither program is there. An empty path means the player cancelled.
std::optional<std::filesystem::path> desktop_file_dialog(const std::string& title,const std::filesystem::path& folder,
                                                         std::initializer_list<std::string_view> extensions);
#endif
} // namespace psii::app
