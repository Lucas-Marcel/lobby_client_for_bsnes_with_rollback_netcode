#pragma once

#include <string>

namespace client::ui {

/// Opens a native file picker dialog and returns true if the user selected a file.
bool browse_open_file(std::string& out_path, const char* title, const char* filter);

/// Opens a native folder picker dialog and returns true if the user selected a folder.
bool browse_folder(std::string& out_path, const char* title);

} // namespace client::ui
