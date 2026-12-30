#pragma once

#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>

// Instructions that the user keeps under a name, such as "my standard for PETG". They stay on this computer, in the
// settings of the app, and only reach a provider when the user picks one and sends it as an ordinary question.
namespace Slic3r { namespace GUI { namespace AssistantSaved {

using Json = nlohmann::json;

constexpr size_t most        = 30;   // instructions
constexpr size_t name_length = 60;   // characters
constexpr size_t text_length = 2000; // characters, as many as the input box takes

// Calls back with every character of a UTF-8 text and its bytes. A broken byte comes as 0xFFFD with nothing.
// Overlong forms and surrogates pass; JSON with Json::error_handler_t::replace makes them harmless.
template<class Each> void each_character(const std::string &text, Each each)
{
    for (size_t i = 0; i < text.size();) {
        const unsigned char lead = text[i];
        const size_t        size = lead < 0x80 ? 1 : lead < 0xC2 ? 0 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : lead < 0xF5 ? 4 : 0;
        bool                whole = size > 0 && i + size <= text.size();
        uint32_t            code  = size == 1 ? lead : lead & (0xFF >> (size + 1));
        for (size_t k = 1; whole && k < size; ++k) {
            whole = ((unsigned char) text[i + k] & 0xC0) == 0x80;
            code  = (code << 6) | (text[i + k] & 0x3F);
        }
        if (!whole) { if (!each(uint32_t(0xFFFD), std::string())) return; ++i; continue; }
        if (!each(code, text.substr(i, size))) return;
        i += size;
    }
}

// Valid UTF-8 without control, invisible or bidirectional characters (a text keeps its line breaks and tabs), without
// spaces around it, and at most `length` characters. Broken bytes and other odd spaces become a space.
inline std::string tidy(const std::string &text, size_t length, bool lines)
{
    std::string out;
    size_t      count = 0;
    bool        cr    = false; // a \n right after a \r belongs to it
    each_character(text, [&](uint32_t code, const std::string &bytes) {
        if (count >= length) return false;
        const bool after_cr = cr;
        cr = code == '\r';
        if (code == '\n' && after_cr) return true;
        if (code == 0x200B || code == 0x200C || code == 0x200D || code == 0x2060 || code == 0xFEFF) return true; // invisible
        const bool odd = bytes.empty() || code < 0x20 || (code >= 0x7F && code <= 0xA0) || code == 0x061C || code == 0x200E || code == 0x200F ||
                         (code >= 0x2028 && code <= 0x202E) || (code >= 0x2061 && code <= 0x206F);
        if (lines && (code == '\n' || code == '\r')) out += '\n';
        else if (lines && code == '\t') out += '\t';
        else out += odd ? std::string(" ") : bytes;
        ++count;
        return true;
    });
    const size_t start = out.find_first_not_of(" \t\n");
    if (start == std::string::npos) return std::string();
    return out.substr(start, out.find_last_not_of(" \t\n") - start + 1);
}

inline std::string tidy_name(const std::string &name) { return tidy(name, name_length, false); }
inline std::string tidy_text(const std::string &text) { return tidy(text, text_length, true); }

// Small letters for the capitals of the Latin, Greek, Cyrillic and Armenian scripts. Every other character, emoji and
// punctuation included, stays as it is, so that names that only look alike stay apart.
inline std::string folded(const std::string &text)
{
    std::string out;
    each_character(text, [&out](uint32_t code, const std::string &bytes) {
        const uint32_t before = code;
        const bool pairs = (code >= 0x100 && code <= 0x12F) || (code >= 0x132 && code <= 0x137) || (code >= 0x14A && code <= 0x177) || (code >= 0x1A0 && code <= 0x1A5) ||
                           (code >= 0x1DE && code <= 0x233) || (code >= 0x460 && code <= 0x52F && code != 0x4C0) || (code >= 0x1E00 && code <= 0x1EFF);
        if ((code >= 'A' && code <= 'Z') || (code >= 0xC0 && code <= 0xDE && code != 0xD7) || (code >= 0x391 && code <= 0x3A9 && code != 0x3A2) || (code >= 0x410 && code <= 0x42F)) code += 32;
        else if (code >= 0x531 && code <= 0x556) code += 48; // Armenian
        else if (code == 0x130) code = 'i';
        else if (code == 0x178) code = 0xFF;
        else if (pairs) code |= 1;
        else if (((code >= 0x139 && code <= 0x148) || (code >= 0x179 && code <= 0x17E)) && code % 2) ++code;
        else if (code == 0x1AF) ++code;
        else if (code >= 0x400 && code <= 0x40F) code += 80;
        else if (code == 0x386) code = 0x3AC;
        else if (code >= 0x388 && code <= 0x38A) code += 37;
        else if (code == 0x38C) code = 0x3CC;
        else if (code == 0x38E || code == 0x38F) code += 63;
        if (code == before) out += bytes;
        else if (code < 0x80) out += char(code);
        else if (code < 0x800) { out += char(0xC0 | (code >> 6)); out += char(0x80 | (code & 0x3F)); }
        else { out += char(0xE0 | (code >> 12)); out += char(0x80 | ((code >> 6) & 0x3F)); out += char(0x80 | (code & 0x3F)); }
        return true;
    });
    return out;
}

// Names are compared without the difference between capitals and small letters.
inline bool same_name(const std::string &a, const std::string &b) { return folded(tidy_name(a)) == folded(tidy_name(b)); }

// The stored list, as the app wrote it or as someone changed it by hand: whatever is not a usable instruction is left out.
inline Json read(const std::string &stored)
{
    Json       list   = Json::array();
    const Json parsed = Json::parse(stored, nullptr, false);
    if (!parsed.is_array()) return list;
    for (const auto &row : parsed) {
        if (list.size() >= most) break;
        if (!row.is_object() || !row.contains("name") || !row.contains("text") || !row["name"].is_string() || !row["text"].is_string()) continue;
        const std::string name = tidy_name(row["name"]), text = tidy_text(row["text"]);
        if (name.empty() || text.empty() || std::any_of(list.begin(), list.end(), [&name](const Json &other) { return same_name(other["name"], name); })) continue;
        list.push_back({{"name", name}, {"text", text}});
    }
    return list;
}

inline std::string write(const Json &list) { return list.dump(-1, ' ', false, Json::error_handler_t::replace); }

// The file with the instructions, and whether the print log may go along with a question.
struct File
{
    Json instructions = Json::array();
    bool share_log    = true;
};

// Nothing if this is not such a file.
inline std::optional<File> read_file(const std::string &stored)
{
    const Json parsed = Json::parse(stored, nullptr, false);
    if (!parsed.is_object() || !parsed.contains("instructions")) return {};
    File file;
    file.instructions = read(parsed["instructions"].dump(-1, ' ', false, Json::error_handler_t::replace));
    file.share_log    = !parsed.contains("share_print_log") || parsed["share_print_log"] == true;
    return file;
}

inline std::string write_file(const File &file)
{
    return Json{{"instructions", file.instructions}, {"share_print_log", file.share_log}}.dump(1, '\t', false, Json::error_handler_t::replace);
}

enum class Saved { Added, Replaced, Same, Empty, Full };

// Keeps a text under a name. An instruction with the same name gets the new text and keeps its place.
inline Saved save(Json &list, const std::string &name, const std::string &text)
{
    const std::string clean_name = tidy_name(name), clean_text = tidy_text(text);
    if (clean_name.empty() || clean_text.empty()) return Saved::Empty;
    for (auto &row : list)
        if (same_name(row["name"], clean_name)) {
            if (row["name"] == clean_name && row["text"] == clean_text) return Saved::Same;
            row = {{"name", clean_name}, {"text", clean_text}};
            return Saved::Replaced;
        }
    if (list.size() >= most) return Saved::Full;
    list.push_back({{"name", clean_name}, {"text", clean_text}});
    return Saved::Added;
}

// Whether there was an instruction with this name.
inline bool forget(Json &list, const std::string &name)
{
    const auto before = list.size();
    list.erase(std::remove_if(list.begin(), list.end(), [&name](const Json &row) { return same_name(row["name"], name); }), list.end());
    return list.size() != before;
}

}}} // namespace Slic3r::GUI::AssistantSaved
