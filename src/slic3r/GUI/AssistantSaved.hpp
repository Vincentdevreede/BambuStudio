#pragma once

#include "AssistantProvider.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <string>

// Instructions that the user keeps under a name, such as "my standard for PETG". They stay on this computer, in the
// settings of the app, and only reach a provider when the user picks one and sends it as an ordinary question.
namespace Slic3r { namespace GUI { namespace AssistantSaved {

using Json = nlohmann::json;

constexpr size_t most        = 30;   // instructions
constexpr size_t name_length = 60;   // characters
constexpr size_t text_length = 2000; // characters, as many as the input box takes

// Valid UTF-8 without control characters (a text keeps its line breaks and tabs), without spaces around it, and at
// most `length` characters. Broken bytes become a space.
inline std::string tidy(const std::string &text, size_t length, bool lines)
{
    std::string out;
    size_t      count = 0;
    for (size_t i = 0; i < text.size() && count < length;) {
        const unsigned char lead = text[i];
        const size_t        size = lead < 0x80 ? 1 : lead < 0xC2 ? 0 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : lead < 0xF5 ? 4 : 0;
        bool                whole = size > 0 && i + size <= text.size();
        for (size_t k = 1; whole && k < size; ++k) whole = ((unsigned char) text[i + k] & 0xC0) == 0x80;
        if (!whole) { out += ' '; ++i; ++count; continue; }
        if (size == 1 && (lead < 0x20 || lead == 0x7F)) {
            if (lead == '\r' && i + 1 < text.size() && text[i + 1] == '\n') { ++i; continue; } // the \n follows
            out += lines && (lead == '\n' || lead == '\r') ? '\n' : lines && lead == '\t' ? '\t' : ' ';
        } else
            out.append(text, i, size);
        i += size;
        ++count;
    }
    const size_t start = out.find_first_not_of(" \t\n");
    if (start == std::string::npos) return std::string();
    return out.substr(start, out.find_last_not_of(" \t\n") - start + 1);
}

inline std::string tidy_name(const std::string &name) { return tidy(name, name_length, false); }
inline std::string tidy_text(const std::string &text) { return tidy(text, text_length, true); }

// Names are compared without the difference between capitals and small letters, in every script.
inline bool same_name(const std::string &a, const std::string &b) { return plain_question(tidy_name(a)) == plain_question(tidy_name(b)); }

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

enum class Saved { Added, Replaced, Empty, Full };

// Keeps a text under a name. An instruction with the same name gets the new text and keeps its place.
inline Saved save(Json &list, const std::string &name, const std::string &text)
{
    const std::string clean_name = tidy_name(name), clean_text = tidy_text(text);
    if (clean_name.empty() || clean_text.empty()) return Saved::Empty;
    for (auto &row : list)
        if (same_name(row["name"], clean_name)) {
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
