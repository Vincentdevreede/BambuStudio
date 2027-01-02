#pragma once
// Provider-neutral contract of the assistant panel. Free of wxWidgets and slicer types, so the
// provider layer can be tested on its own (tests/assistant_provider).
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <functional>
#include <locale>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace Slic3r { namespace GUI {

enum class AssistantProblem { None, NotInstalled, NotSignedIn, Other };

// Texts are written in English here; the app installs the translation. Every %s is replaced by a value.
inline std::function<std::string(const char *)> assistant_translator;
inline std::string assistant_text(const char *text, const std::vector<std::string> &values = {})
{
    std::string line = assistant_translator ? assistant_translator(text) : text;
    size_t      at   = 0;
    for (const auto &value : values) {
        at = line.find("%s", at);
        if (at == std::string::npos) break;
        line.replace(at, 2, value);
        at += value.size();
    }
    return line;
}

struct AssistantReply
{
    nlohmann::json   content; // normalized, see normalize_assistant_reply()
    std::string      error;   // user-facing text, empty on success
    AssistantProblem problem = AssistantProblem::None;
    std::string      model;   // the model that answered, when the provider reports it

    static AssistantReply failure(const std::string &error, AssistantProblem problem = AssistantProblem::Other) { return {nullptr, error, problem, {}}; }
};

// ---- Less to send -------------------------------------------------------------------------------
// What hardly ever changes goes with the instructions, which a provider keeps in its cache between questions. What goes
// with every question is as short as it can be without leaving anything out: the instructions tell what a missing field means.

// Leaves only the values that differ from the default in settings, and returns what each setting is: its name, unit,
// limits, choices and default.
inline nlohmann::json take_setting_info(nlohmann::json &settings)
{
    nlohmann::json info = nlohmann::json::object(), values = nlohmann::json::object();
    for (auto &[key, row] : settings.items()) {
        if (!row.contains("default") || row["default"] != row["value"]) values[key] = row["value"];
        row.erase("value");
        info[key] = std::move(row);
    }
    settings = std::move(values);
    return info;
}

// The same for the settings of filaments. Their limits depend on the filament, so those stay with the value.
inline nlohmann::json take_filament_info(nlohmann::json &profiles)
{
    nlohmann::json info = nlohmann::json::object();
    for (auto &profile : profiles)
        for (auto &[key, row] : profile["settings"].items())
            for (const char *fixed : {"name", "unit"})
                if (row.contains(fixed)) {
                    info[key][fixed] = row[fixed];
                    row.erase(fixed);
                }
    return info;
}

// Leaves out what speaks for itself, and gives a copy of an object only by where it differs from the first one.
inline void shorten_objects(nlohmann::json &objects)
{
    std::vector<std::pair<nlohmann::json, size_t>> shown; // without what may differ
    for (size_t i = 0; i < objects.size(); ++i) {
        auto &object = objects[i];
        if (object.value("instances", 0) == 1) object.erase("instances");
        for (auto &part : object["parts"]) {
            if (part.contains("selected") && part["selected"] == false) part.erase("selected");
            if (part.contains("solid") && part["solid"] == true) part.erase("solid");
            if (part.contains("slots") && part["slots"] == nlohmann::json::array({part["slot"]})) part.erase("slots");
        }
        nlohmann::json key = object;
        for (const char *own : {"index", "name", "plate", "position_mm"}) key.erase(own);
        const auto same = std::find_if(shown.begin(), shown.end(), [&key](const auto &one) { return one.first == key; });
        if (same == shown.end()) {
            shown.emplace_back(std::move(key), i);
            continue;
        }
        nlohmann::json row = {{"same_as", same->second}};
        for (const char *own : {"index", "name", "plate", "position_mm"})
            if (object.contains(own) && (std::string(own) == "index" || object[own] != objects[same->second].value(own, nlohmann::json()))) row[own] = object[own];
        object = std::move(row);
    }
}

// And the same for the measurements, which are a row per object.
inline void shorten_checks(nlohmann::json &checks)
{
    std::vector<std::pair<nlohmann::json, nlohmann::json>> shown;
    for (auto &check : checks) {
        nlohmann::json key = check;
        key.erase("object");
        const auto same = std::find_if(shown.begin(), shown.end(), [&key](const auto &one) { return one.first == key; });
        if (same == shown.end()) shown.emplace_back(std::move(key), check["object"]);
        else check = {{"object", check["object"]}, {"same_as", same->second}};
    }
}

// Leaves out the settings of earlier prints that are the same now, and names the ones the user has changed since a profile
// of which the entry says nothing. settings: of the process, changed: those of them that differ from the profile;
// filaments: by profile.
inline void shorten_log(nlohmann::json &log, const nlohmann::json &settings, const nlohmann::json &filaments, const nlohmann::json &changed)
{
    auto differ = [](nlohmann::json &then, const nlohmann::json &now) {
        if (!then.is_object() || !now.is_object()) return;
        for (auto it = then.begin(); it != then.end();)
            if (now.contains(it.key()) && now[it.key()] == it.value()) it = then.erase(it);
            else ++it;
    };
    for (auto &entry : log) {
        if (entry.contains("settings") && entry["settings"].is_object()) {
            for (const auto &row : changed.items())
                if (!entry["settings"].contains(row.key())) entry["not_recorded"].push_back(row.key());
            differ(entry["settings"], settings);
        }
        if (!entry.contains("filaments") || !entry["filaments"].is_array()) continue;
        for (auto &filament : entry["filaments"])
            if (filament.contains("settings") && filament.contains("name") && filament["name"].is_string()) differ(filament["settings"], filaments.value(filament["name"].get<std::string>(), nlohmann::json()));
    }
}

// Empty means: whatever the provider uses by default.
struct AssistantOptions { std::string model, effort; };

struct AssistantModel
{
    std::string              id, label;
    std::vector<std::string> efforts;
    std::string              warning; // must be confirmed before the model is used
};

// Model and effort names end up on a command line, so only plain names pass.
inline bool is_assistant_option(const std::string &name)
{
    return !name.empty() && name.size() <= 64 && isalnum((unsigned char) name[0]) &&
           std::all_of(name.begin(), name.end(), [](unsigned char c) { return c != 0 && c < 128 && (isalnum(c) || strchr("._-[]", c)); });
}

// From fast to thorough. Other levels a provider may have are not meant for one short answer.
inline const std::vector<std::string> &assistant_efforts()
{
    static const std::vector<std::string> efforts = {"low", "medium", "high", "xhigh", "max"};
    return efforts;
}

// The whole lifecycle runs on the GUI thread and never blocks on the provider. A provider only
// returns text and proposed actions; it has no access to the model and cannot change anything.
// How much of one limit of a subscription has been used.
struct AssistantLimit
{
    int          minutes = 0; // the period it is for, such as 300 or 10080
    double       used    = 0; // percent
    std::int64_t resets  = 0; // when it starts again, in seconds since 1970; 0: not known
    std::string  model;       // set if it only counts for one model
};

class AssistantProvider
{
public:
    enum class State { Idle, Running, Finished };

    virtual ~AssistantProvider() = default;
    virtual const char *name() const = 0;
    // Both report their outcome, including every failure, through poll() and take().
    // photo: the bytes of a JPEG that goes along with this question only, or empty.
    virtual void start(const std::string &instructions, const std::string &data, const AssistantOptions &options, const std::string &photo = {}) = 0;
    // Checks installation and login and collects models(). Sends no question and no project data.
    virtual void probe() = 0;
    // Only asks how much of the subscription has been used; no model gets a question.
    virtual void measure() = 0;
    virtual std::vector<AssistantLimit> limits() const = 0; // of the last measurement, empty if not known
    virtual std::vector<AssistantModel> models() const = 0;
    virtual State          poll()   = 0;
    virtual AssistantReply take()   = 0; // valid once poll() returned Finished
    virtual void           cancel() = 0; // also removes everything the request left on disk

    static constexpr const char *contract =
        R"({"type":"object","properties":{"answer":{"type":"string"},"direct":{"type":"boolean"},"actions":{"type":"array","items":{"type":"object","properties":{)"
        R"("type":{"type":"string","enum":["remove","set","filament","rotate","scale","move","copy","orient","arrange","slice","profile","pause","swap","plate","bed","support","cut","mirror","rename","split","merge","range","text","logo","shape","design","align","kind","save","export","distribute","printable","repair","simplify","smooth","units","retext","info"]},)"
        R"("objects":{"type":"array","items":{"type":"integer"}},"parts":{"type":"array","items":{"type":"integer"}},)"
        R"("setting":{"type":"string"},"value":{"type":"string"},"x":{"type":"number"},"y":{"type":"number"},"z":{"type":"number"},"variant":{"type":"integer"},)"
        R"("pieces":{"type":"array","items":{"type":"object","properties":{"shape":{"type":"string","enum":["box","cylinder","sphere","ring","outline","turned","text"]},"hole":{"type":"boolean"},"slot":{"type":"integer"},)"
        R"("size":{"type":"array","items":{"type":"number"}},"at":{"type":"array","items":{"type":"number"}},"turn":{"type":"array","items":{"type":"number"}},)"
        R"("taper":{"type":"number"},"corner":{"type":"number"},"round":{"type":"number"},"count":{"type":"integer"},"points":{"type":"array","items":{"type":"number"}},"smooth":{"type":"boolean"},"text":{"type":"string"},"part":{"type":"string"}},)"
        R"("required":["shape","hole","slot","size","at","turn","taper","corner","round","count","points","smooth","text","part"],"additionalProperties":false}}},)"
        R"("required":["type","objects","parts","setting","value","x","y","z","variant","pieces"],"additionalProperties":false}},)"
        R"("next":{"type":"string"}},"required":["answer","direct","actions","next"],"additionalProperties":false})";

    // The same, in which what mostly is 0 or empty can be left out, for a provider that allows that. Written answers are
    // the most expensive part. Where an action is about is never optional: without it, it could be about everything.
    static std::string short_contract()
    {
        auto  schema                     = nlohmann::json::parse(contract);
        auto &action                     = schema["properties"]["actions"]["items"];
        action["required"]               = {"type", "objects", "parts", "setting", "value"};
        action["properties"]["pieces"]["items"]["required"] = {"shape", "size", "at"};
        return schema.dump();
    }
};

inline std::string assistant_base64(const std::string &bytes)
{
    static const char *letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string text;
    text.reserve((bytes.size() + 2) / 3 * 4);
    for (size_t i = 0; i < bytes.size(); i += 3) {
        unsigned bits = 0;
        for (size_t k = 0; k < 3; ++k) bits = bits << 8 | (i + k < bytes.size() ? (unsigned char) bytes[i + k] : 0);
        for (size_t k = 0; k < 4; ++k) text += i + k <= bytes.size() ? letters[bits >> (18 - 6 * k) & 63] : '=';
    }
    return text;
}

// Reads a complete number such as "0.2", "0,2" or "15%". Anything else is refused: the settings of the
// slicer would silently read "4abc" as 4.
inline bool parse_assistant_number(std::string text, double &value, bool &percent)
{
    const auto from = text.find_first_not_of(' '), to = text.find_last_not_of(' ');
    if (from == std::string::npos) return false;
    text    = text.substr(from, to - from + 1);
    percent = text.back() == '%';
    if (percent) text.pop_back();
    while (!text.empty() && text.back() == ' ') text.pop_back();
    std::replace(text.begin(), text.end(), ',', '.');
    if (text.empty() || text.find_first_not_of("+-.0123456789") != std::string::npos) return false;
    std::istringstream stream(text);
    stream.imbue(std::locale::classic());
    return bool(stream >> value) && stream.peek() == std::istringstream::traits_type::eof() && std::isfinite(value);
}

// The usual name of a colour such as "#FFC12F". Models often read the code itself wrong.
inline std::string colour_name(const std::string &code)
{
    if (code.size() < 7 || code[0] != '#' || !std::all_of(code.begin() + 1, code.begin() + 7, [](unsigned char c) { return std::isxdigit(c); })) return {};
    double rgb[3];
    for (int i = 0; i < 3; ++i) rgb[i] = std::stoi(code.substr(1 + 2 * i, 2), nullptr, 16) / 255.;
    const double high = std::max({rgb[0], rgb[1], rgb[2]}), low = std::min({rgb[0], rgb[1], rgb[2]}), range = high - low;
    if (high < 0.16) return "black";
    if (range < 0.09 || range / high < 0.12) return high > 0.92 ? "white" : high > 0.7 ? "light grey" : high > 0.35 ? "grey" : "dark grey";
    double hue = high == rgb[0] ? (rgb[1] - rgb[2]) / range : high == rgb[1] ? 2 + (rgb[2] - rgb[0]) / range : 4 + (rgb[0] - rgb[1]) / range;
    hue        = hue < 0 ? hue * 60 + 360 : hue * 60;
    const double light = (high + low) / 2;
    if (hue >= 12 && hue < 48 && high < 0.72) return "brown";
    if (hue >= 20 && hue < 60 && light > 0.75 && range / high < 0.45) return "beige";
    std::string name = hue < 15 || hue >= 348 ? "red" : hue < 40 ? "orange" : hue < 68 ? "yellow" : hue < 165 ? "green" : hue < 195 ? "turquoise" : hue < 250 ? "blue" : hue < 290 ? "purple" : "pink";
    if ((name == "red" || name == "purple") && light > 0.72) name = name == "red" ? "pink" : "light purple";
    else if (light < 0.25) name = "dark " + name;
    else if (light > 0.75 && name != "pink") name = "light " + name;
    return name;
}

// Reads a colour such as "#00ae42" as "#00AE42". Anything else is refused.
inline bool parse_assistant_colour(const std::string &text, std::string &code)
{
    if (text.size() != 7 || text[0] != '#' || !std::all_of(text.begin() + 1, text.end(), [](unsigned char c) { return std::isxdigit(c); })) return false;
    code = text;
    std::transform(code.begin(), code.end(), code.begin(), [](unsigned char c) { return char(std::toupper(c)); });
    return true;
}

// The pieces of a drawing, each with exactly the fields of the contract. Returns false if they cannot be used.
// total: how many pieces there are so far, copies included.
inline bool normalize_assistant_pieces(const nlohmann::json &raw, nlohmann::json &clean, int &total)
{
    using Json = nlohmann::json;
    static const std::vector<std::string> shapes = {"box", "cylinder", "sphere", "ring", "outline", "turned", "text"};
    clean = Json::array();
    if (!raw.is_array() || raw.empty() || raw.size() > 80) return false;
    auto number = [](const Json &value, double most) { return value.is_number() && std::isfinite(value.get<double>()) && std::abs(value.get<double>()) <= most; };
    for (const auto &piece : raw) {
        if (!piece.is_object()) return false;
        const Json shape = piece.value("shape", Json());
        if (!shape.is_string() || std::find(shapes.begin(), shapes.end(), shape.get<std::string>()) == shapes.end()) return false;
        Json row = {{"shape", shape}};
        for (const char *key : {"hole", "smooth"}) {
            row[key] = piece.value(key, Json(false));
            if (!row[key].is_boolean()) return false;
        }
        for (const char *key : {"slot", "count"}) {
            const Json value = piece.value(key, Json(0));
            if (!value.is_number_integer() || value < 0 || value > 72) return false;
            row[key] = value.get<int>();
        }
        total += std::max(1, row["count"].get<int>());
        for (const char *key : {"size", "at", "turn"}) {
            Json value = piece.value(key, Json::array());
            if (!value.is_array() || value.size() > 3) return false;
            while (value.size() < 3) value.push_back(0);
            for (const auto &one : value)
                if (!number(one, 1000)) return false;
            row[key] = value;
        }
        for (const char *key : {"taper", "corner", "round"}) {
            const Json value = piece.value(key, Json(0));
            if (!number(value, 1000)) return false;
            row[key] = key == std::string("taper") ? std::clamp(value.get<double>(), -300., 100.) : std::max(0., value.get<double>());
        }
        row["points"] = piece.value("points", Json::array());
        if (!row["points"].is_array() || row["points"].size() > 400 || row["points"].size() % 2) return false;
        for (const auto &one : row["points"])
            if (!number(one, 1000)) return false;
        for (const char *key : {"text", "part"}) {
            row[key] = piece.value(key, Json(""));
            if (!row[key].is_string() || row[key].get_ref<const std::string &>().size() > 120) return false;
        }
        clean.push_back(row);
    }
    return total <= 400;
}

// Reduces whatever a provider returned to {"answer":string,"direct":bool,"actions":[...],"next":string}, in which every
// action has exactly the fields of the contract. "direct" means that the provider had no doubt about it, "next" is what it
// wants to do in another round, or empty.
// Every provider goes through here. Whether an action makes sense for the project is checked by the app.
inline AssistantReply normalize_assistant_reply(const nlohmann::json &raw)
{
    using Json = nlohmann::json;
    const AssistantReply invalid = AssistantReply::failure(assistant_text("No valid answer was received. Please ask again."));
    if (!raw.is_object()) return invalid;
    const auto answer = raw.find("answer"), actions = raw.find("actions");
    if (answer == raw.end() || actions == raw.end() || !answer->is_string() || !actions->is_array() || actions->size() > 40) return invalid;
    const std::string text = answer->get<std::string>();
    if (text.empty() || text.size() > 32768) return invalid;

    static const std::vector<std::string> types = {"remove", "set", "filament", "rotate", "scale", "move", "copy", "orient", "arrange", "slice", "profile", "pause", "swap", "plate", "bed", "support", "cut", "mirror", "rename", "split", "merge", "range", "text", "logo", "shape", "design", "align", "kind", "save", "export", "distribute", "printable", "repair", "simplify", "smooth", "units", "retext", "info"};
    Json clean = Json::array();
    int  drawn = 0;
    for (const auto &action : *actions) {
        if (!action.is_object()) return invalid;
        Json row;
        for (const char *key : {"type", "setting", "value"}) {
            const auto   field = action.find(key);
            const size_t limit = key == std::string("value") && row["type"] == "info" ? 32768 : 120; // a description is a whole text
            if (field == action.end() || !field->is_string() || field->get_ref<const std::string &>().size() > limit) return invalid;
            row[key] = *field;
        }
        if (std::find(types.begin(), types.end(), row["type"].get<std::string>()) == types.end()) return invalid;
        for (const char *key : {"x", "y", "z"}) {
            const Json field = action.value(key, Json(0)); // see short_contract()
            if (!field.is_number()) return invalid;
            const double number = field.get<double>();
            if (!std::isfinite(number) || std::abs(number) > 100000) return invalid;
            row[key] = number;
        }
        const Json variant = action.value("variant", Json(0));
        if (!variant.is_number_integer() || variant < 0 || variant > 4) return invalid;
        row["variant"] = variant.get<int>();
        for (const char *key : {"objects", "parts"}) {
            const auto field = action.find(key);
            if (field == action.end() || !field->is_array() || field->size() > 1000) return invalid;
            std::vector<int> indices;
            for (const auto &index : *field) {
                if (!index.is_number_integer() || index.get<long long>() < 0 || index.get<long long>() > 1000000) return invalid;
                indices.push_back(index.get<int>());
            }
            if (row["type"] == "align" || row["type"] == "merge") { // the first one stays where it is, so the order matters
                std::vector<int> once;
                for (int index : indices)
                    if (std::find(once.begin(), once.end(), index) == once.end()) once.push_back(index);
                indices = once;
            } else if (key == std::string("objects") || (row["type"] != "logo" && (row["type"] != "text" || !row["objects"].empty()))) { // for a logo and a name plate these are filaments in a fixed order
                std::sort(indices.begin(), indices.end());
                indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
            }
            row[key] = indices;
        }
        if (row["type"] == "design" && !normalize_assistant_pieces(action.value("pieces", Json()), row["pieces"], drawn)) return invalid;
        clean.push_back(row);
    }
    AssistantReply reply;
    const Json next = raw.value("next", Json());
    const bool more = next.is_string() && next.get_ref<const std::string &>().size() <= 2000 && next.get_ref<const std::string &>().find_first_not_of(" \t\r\n") != std::string::npos;
    reply.content = {{"answer", text}, {"direct", !clean.empty() && raw.value("direct", Json()) == true}, {"actions", clean}, {"next", more ? next : Json("")}};
    return reply;
}

}} // namespace Slic3r::GUI
