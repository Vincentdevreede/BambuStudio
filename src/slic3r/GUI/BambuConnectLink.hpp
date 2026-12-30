#pragma once

#include <string>

namespace Slic3r { namespace GUI {

// The link with which Bambu Connect takes over a sliced file. Bambu Lab documents it for other slicers:
// https://wiki.bambulab.com/en/software/third-party-integration
inline std::string bambu_connect_link(const std::string& path, const std::string& name)
{
    auto encode = [](const std::string& text) {
        static const char digits[] = "0123456789ABCDEF";
        std::string       result;
        for (const unsigned char c : text)
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
                result += char(c);
            else
                result = result + '%' + digits[c >> 4] + digits[c & 15];
        return result;
    };
    return "bambu-connect://import-file?path=" + encode(path) + "&name=" + encode(name) + "&version=v1.0.0";
}

// The program in a command of the Windows registry, such as: "C:\Program Files\App\app.exe" "%1"
inline std::wstring program_of_command(const std::wstring& command)
{
    const size_t begin = command.find_first_not_of(L' ');
    if (begin == std::wstring::npos)
        return {};
    if (command[begin] == L'"') {
        const size_t end = command.find(L'"', begin + 1);
        return end == std::wstring::npos ? std::wstring() : command.substr(begin + 1, end - begin - 1);
    }
    // Without quotes the path can still contain spaces.
    size_t end = command.find(L".exe", begin);
    if (end == std::wstring::npos)
        end = command.find(L".EXE", begin);
    return end == std::wstring::npos ? command.substr(begin, command.find(L' ', begin) - begin) : command.substr(begin, end + 4 - begin);
}

}} // namespace Slic3r::GUI
