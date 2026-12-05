#include "ui/FileDialogs.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>
#endif

namespace client::ui {

bool browse_open_file(std::string& out_path, const char* title, const char* filter) {
#ifdef _WIN32
    char file_buf[MAX_PATH] = {};
    OPENFILENAMEA ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = filter ? filter : "All Files (*.*)\0*.*\0";
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = sizeof(file_buf);
    ofn.lpstrTitle = title ? title : "Select File";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (GetOpenFileNameA(&ofn)) {
        out_path = file_buf;
        return true;
    }
#else
    (void)out_path;
    (void)title;
    (void)filter;
#endif
    return false;
}

bool browse_folder(std::string& out_path, const char* title) {
#ifdef _WIN32
    BROWSEINFOA bi{};
    bi.lpszTitle = title ? title : "Select Folder";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;

    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderA(&bi);
    if (pidl) {
        char path_buf[MAX_PATH] = {};
        const bool ok = SHGetPathFromIDListA(pidl, path_buf) != FALSE;
        CoTaskMemFree(pidl);
        if (ok) {
            out_path = path_buf;
            return true;
        }
    }
#else
    (void)out_path;
    (void)title;
#endif
    return false;
}

} // namespace client::ui
