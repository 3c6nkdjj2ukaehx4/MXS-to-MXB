// Asking for folders once and remembering them in a text file beside the executable.
#pragma once

#include <windows.h>
#include <shlobj.h>

#undef small // a leftover macro in the Windows headers

#include <functional>
#include <iostream>
#include <string>

#include "common.hpp"

inline fs::path exeFolder()
{
    std::wstring buffer(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    buffer.resize(length);
    return fs::path(buffer).parent_path();
}

inline fs::path documentsFolder()
{
    PWSTR raw = nullptr;
    fs::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &raw))) out = raw;
    CoTaskMemFree(raw);
    return out;
}

// A line typed (or dragged) into the console, without surrounding quotes. False at end of input.
inline bool readLine(std::string& line)
{
    std::wstring wide;
    DWORD mode = 0;
    const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    if (GetConsoleMode(input, &mode)) {
        // Read the console as Unicode so that folders with accented names work.
        wchar_t buffer[4096];
        DWORD read = 0;
        if (!ReadConsoleW(input, buffer, 4096, &read, nullptr) || read == 0) return false;
        wide.assign(buffer, read);
    } else {
        std::string bytes;
        if (!std::getline(std::cin, bytes)) return false;
        wide = fs::u8path(bytes).wstring();
    }
    const size_t a = wide.find_first_not_of(L" \t\r\n\"");
    const size_t b = wide.find_last_not_of(L" \t\r\n\"");
    line = a == std::wstring::npos ? "" : fs::path(wide.substr(a, b - a + 1)).u8string();
    return true;
}

// Returns the folder stored in `file` beside the executable, asking for it if there is none yet
// (or it no longer passes `valid`). `valid` returns an empty string, or why the folder is wrong.
inline fs::path rememberedFolder(const std::string& file, const std::string& question, const fs::path& suggestion,
                                 const std::function<std::string(const fs::path&)>& valid)
{
    const fs::path store = exeFolder() / file;
    if (fs::is_regular_file(store)) {
        std::string saved = readText(store);
        saved = saved.substr(0, saved.find('\n'));
        if (!saved.empty() && valid(fs::u8path(saved)).empty()) return fs::u8path(saved);
        std::cout << "The folder in " << file << " no longer works.\n";
    }
    const bool offer = !suggestion.empty() && valid(suggestion).empty();
    for (;;) {
        std::cout << question << "\n";
        if (offer) std::cout << "Press Enter to use " << suggestion.u8string() << "\n";
        std::cout << "> " << std::flush;
        std::string answer;
        if (!readLine(answer)) fail("no folder given; put its path in " + store.u8string());
        const fs::path folder = answer.empty() && offer ? suggestion : fs::u8path(answer);
        const std::string problem = folder.empty() ? "Please type a folder." : valid(folder);
        if (problem.empty()) {
            const std::string text = fs::absolute(folder).u8string();
            writeText(store, text);
            std::cout << "Saved to " << store.u8string() << "\n";
            return fs::u8path(text);
        }
        std::cout << problem << "\n";
    }
}

// True if the console window was opened for this program alone, so it closes when the program ends.
inline bool ownsConsole()
{
    DWORD ids[2];
    return GetConsoleProcessList(ids, 2) == 1;
}

inline void pauseBeforeClosing()
{
    if (!ownsConsole()) return;
    std::cout << "\nPress Enter to close." << std::flush;
    std::string ignored;
    readLine(ignored);
}
