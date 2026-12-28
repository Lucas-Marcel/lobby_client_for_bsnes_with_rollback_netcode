#include "ui/FileDialogs.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>

#include <string>
#include <vector>

namespace {

std::wstring utf8_to_wide(const char* s) {
    if (!s || !*s) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (n <= 1) return {};
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
    w.pop_back();
    return w;
}

std::wstring multi_sz_utf8_to_wide(const char* filter) {
    if (!filter) return {};
    std::wstring out;
    const char* p = filter;
    while (*p) {
        std::wstring part = utf8_to_wide(p);
        out.append(part);
        out.push_back(L'\0');
        while (*p) ++p;
        ++p;
    }
    out.push_back(L'\0');
    return out;
}

std::string wide_to_utf8(const wchar_t* w) {
    if (!w || !*w) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    s.pop_back();
    return s;
}

} // namespace
#endif

namespace client::ui {

bool browse_open_file(std::string& out_path, const char* title, const char* filter) {
#ifdef _WIN32
    wchar_t file_buf[MAX_PATH] = {};
    const std::wstring wfilter = filter
        ? multi_sz_utf8_to_wide(filter)
        : std::wstring(L"All Files (*.*)\0*.*\0", 21);
    const std::wstring wtitle = utf8_to_wide(title ? title : "Select File");
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = wfilter.c_str();
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = wtitle.c_str();
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (GetOpenFileNameW(&ofn)) {
        out_path = wide_to_utf8(file_buf);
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
    const std::wstring wtitle = utf8_to_wide(title ? title : "Select Folder");
    BROWSEINFOW bi{};
    bi.lpszTitle = wtitle.c_str();
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;

    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (pidl) {
        wchar_t path_buf[MAX_PATH] = {};
        const bool ok = SHGetPathFromIDListW(pidl, path_buf) != FALSE;
        CoTaskMemFree(pidl);
        if (ok) {
            out_path = wide_to_utf8(path_buf);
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
