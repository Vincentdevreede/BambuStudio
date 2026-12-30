#pragma once

#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

// The print log: what went well or wrong with a print, with the printer, the filaments and the settings of that moment.
// It stays on this computer. A provider only sees the entries for the printer and the filaments of the open project, and
// only while the user allows that.
namespace Slic3r { namespace GUI { namespace AssistantLog {

using Json = nlohmann::json;

constexpr size_t most        = 200; // entries; the oldest go first
constexpr size_t note_length = 300; // characters
constexpr size_t shared      = 10;  // entries that a provider gets at most
constexpr size_t room        = 16000; // bytes of JSON that a provider gets at most, so that the project keeps its place

// Valid UTF-8, one line, without control, invisible or bidirectional characters, without spaces around it, and at most
// `length` characters. Broken bytes become a space.
inline std::string tidy(const std::string &text, size_t length)
{
    std::string out;
    size_t      count = 0;
    for (size_t i = 0; i < text.size() && count < length;) {
        const unsigned char lead = text[i];
        const size_t        size = lead < 0x80 ? 1 : lead < 0xC2 ? 0 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : lead < 0xF5 ? 4 : 0;
        bool                whole = size > 0 && i + size <= text.size();
        uint32_t            code  = size == 1 ? lead : lead & (0xFF >> (size + 1));
        for (size_t k = 1; whole && k < size; ++k) {
            whole = ((unsigned char) text[i + k] & 0xC0) == 0x80;
            code  = (code << 6) | (text[i + k] & 0x3F);
        }
        const bool hidden = code < 0x20 || (code >= 0x7F && code < 0xA0) || code == 0x061C || (code >= 0x200B && code <= 0x200F) ||
                            (code >= 0x2028 && code <= 0x202E) || (code >= 0x2060 && code <= 0x206F) || code == 0xFEFF || (code >= 0xD800 && code <= 0xDFFF);
        if (!whole || hidden) out += ' ';
        else out.append(text, i, size);
        i += whole ? size : 1;
        ++count;
    }
    const size_t start = out.find_first_not_of(' ');
    return start == std::string::npos ? std::string() : out.substr(start, out.find_last_not_of(' ') - start + 1);
}

// The name of a profile without the printer it is for: "Bambu PLA Basic @BBL A1" becomes "Bambu PLA Basic".
inline std::string base_name(const std::string &profile) { return tidy(profile.substr(0, profile.find(" @")), 100); }

inline bool is_key(const std::string &key)
{
    return !key.empty() && key.size() <= 60 && std::all_of(key.begin(), key.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

// Settings as names with short texts, such as {"layer_height": "0.2"}.
inline Json settings_of(const Json &from, size_t at_most)
{
    Json settings = Json::object();
    if (!from.is_object()) return settings;
    for (const auto &[key, value] : from.items()) {
        if (settings.size() >= at_most) break;
        if (!is_key(key) || !value.is_string()) continue;
        if (std::string text = tidy(value.get<std::string>(), 40); !text.empty()) settings[key] = std::move(text);
    }
    return settings;
}

inline bool is_date(const std::string &date)
{
    return date.size() == 10 && date[4] == '-' && date[7] == '-' &&
           std::all_of(date.begin(), date.end(), [](char c) { return (c >= '0' && c <= '9') || c == '-'; });
}

// One entry as the app wrote it, or nothing if it is not usable. Unknown fields are left out.
inline Json entry_of(const Json &row)
{
    auto text = [&row](const char *key, size_t length) { return row.contains(key) && row[key].is_string() ? tidy(row[key].get<std::string>(), length) : std::string(); };
    // The page reads ids as numbers, which are exact up to 2^53.
    if (!row.is_object() || !row.contains("id") || !row["id"].is_number_integer() || row["id"].get<std::int64_t>() <= 0 || row["id"].get<std::int64_t>() > (std::int64_t(1) << 53))
        return nullptr;
    const std::string outcome = text("outcome", 4), date = text("date", 10), printer = text("printer", 100);
    if ((outcome != "good" && outcome != "bad") || !is_date(date) || printer.empty()) return nullptr;
    Json filaments = Json::array();
    if (row.contains("filaments") && row["filaments"].is_array())
        for (const auto &filament : row["filaments"]) {
            if (filaments.size() >= 16) break;
            if (!filament.is_object() || !filament.contains("name") || !filament["name"].is_string()) continue;
            const std::string name  = tidy(filament["name"], 100);
            std::string       color = filament.contains("color") && filament["color"].is_string() ? filament["color"].get<std::string>() : std::string();
            const bool        code  = (color.size() == 7 || color.size() == 9) && color[0] == '#' &&
                                      std::all_of(color.begin() + 1, color.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); });
            const Json        slot  = filament.value("slot", Json(0));
            if (name.empty()) continue;
            filaments.push_back({{"name", name}, {"slot", slot.is_number_integer() && slot >= 1 && slot <= 64 ? slot.get<int>() : 0}, {"color", code ? color : std::string()},
                                 {"settings", settings_of(filament.value("settings", Json::object()), 20)}});
        }
    return {{"id", row["id"]}, {"date", date}, {"outcome", outcome}, {"note", text("note", note_length)}, {"project", text("project", 60)},
            {"printer", printer}, {"model", text("model", 60)}, {"plate_type", text("plate_type", 60)}, {"process", text("process", 100)},
            {"filaments", filaments}, {"settings", settings_of(row.value("settings", Json::object()), 40)}};
}

// Whether this is a log at all, even an empty one. A file that is not, is kept aside instead of being written over.
inline bool parses(const std::string &stored) { return Json::parse(stored, nullptr, false).is_array(); }

// The stored log, oldest first. What is not usable is left out, and so is a second entry with the same id.
inline Json read(const std::string &stored)
{
    Json       log    = Json::array();
    const Json parsed = Json::parse(stored, nullptr, false);
    if (!parsed.is_array()) return log;
    for (const auto &row : parsed) {
        Json entry = entry_of(row);
        if (entry.is_null() || std::any_of(log.begin(), log.end(), [&entry](const Json &other) { return other["id"] == entry["id"]; })) continue;
        log.push_back(std::move(entry));
    }
    if (log.size() > most) log.erase(log.begin(), log.end() - most);
    return log;
}

inline std::string write(const Json &log) { return log.dump(1, '\t', false, Json::error_handler_t::replace); }

// Whether the entry could be added.
inline bool add(Json &log, const Json &row)
{
    Json entry = entry_of(row);
    if (entry.is_null() || std::any_of(log.begin(), log.end(), [&entry](const Json &other) { return other["id"] == entry["id"]; })) return false;
    log.push_back(std::move(entry));
    if (log.size() > most) log.erase(log.begin(), log.end() - most);
    return true;
}

inline bool forget(Json &log, std::int64_t id)
{
    const auto before = log.size();
    log.erase(std::remove_if(log.begin(), log.end(), [id](const Json &entry) { return entry["id"] == id; }), log.end());
    return log.size() != before;
}

// What a provider gets: the newest entries for this printer model with at least one of these filaments, without the id
// and the name of the project, and together at most `bytes` of JSON. A printer without a model, such as one made by the
// user, counts by the name of its profile.
inline Json for_provider(const Json &log, const std::string &model, const std::string &printer, const std::vector<std::string> &filaments, size_t bytes = room)
{
    std::vector<std::string> wanted;
    for (const auto &name : filaments) wanted.push_back(base_name(name));
    Json   rows = Json::array();
    size_t size = 2;
    for (auto entry = log.rbegin(); entry != log.rend() && rows.size() < shared; ++entry) {
        if (model.empty() ? printer.empty() || !(*entry)["model"].get_ref<const std::string &>().empty() || (*entry)["printer"] != printer : (*entry)["model"] != model) continue;
        const auto &used = (*entry)["filaments"];
        if (!std::any_of(used.begin(), used.end(), [&wanted](const Json &filament) { return std::find(wanted.begin(), wanted.end(), base_name(filament["name"])) != wanted.end(); })) continue;
        Json row = *entry;
        row.erase("id");
        row.erase("project");
        // The settings of the other filaments of that print say little about this one.
        for (auto &filament : row["filaments"])
            if (std::find(wanted.begin(), wanted.end(), base_name(filament["name"])) == wanted.end()) filament.erase("settings");
        size += row.dump(-1, ' ', false, Json::error_handler_t::replace).size() + 1;
        if (size > bytes) break; // older entries matter less than this one
        rows.push_back(std::move(row));
    }
    return rows;
}

}}} // namespace Slic3r::GUI::AssistantLog
