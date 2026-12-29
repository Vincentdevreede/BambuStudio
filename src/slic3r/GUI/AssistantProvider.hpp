#pragma once
// Provider-neutral contract of the assistant panel. Free of wxWidgets and slicer types, so the
// provider layer can be tested on its own (tests/assistant_provider).
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <locale>
#include <sstream>
#include <string>
#include <vector>

namespace Slic3r { namespace GUI {

enum class AssistantProblem { None, NotInstalled, NotSignedIn, Other };

struct AssistantReply
{
    nlohmann::json   content; // normalized, see normalize_assistant_reply()
    std::string      error;   // user-facing text, empty on success
    AssistantProblem problem = AssistantProblem::None;
    std::string      model;   // the model that answered, when the provider reports it

    static AssistantReply failure(const std::string &error, AssistantProblem problem = AssistantProblem::Other) { return {nullptr, error, problem, {}}; }
};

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
class AssistantProvider
{
public:
    enum class State { Idle, Running, Finished };

    virtual ~AssistantProvider() = default;
    virtual const char *name() const = 0;
    // Both report their outcome, including every failure, through poll() and take().
    virtual void start(const std::string &instructions, const std::string &data, const AssistantOptions &options) = 0;
    // Checks installation and login and collects models(). Sends no question and no project data.
    virtual void probe() = 0;
    virtual std::vector<AssistantModel> models() const = 0;
    virtual State          poll()   = 0;
    virtual AssistantReply take()   = 0; // valid once poll() returned Finished
    virtual void           cancel() = 0; // also removes everything the request left on disk

    static constexpr const char *contract =
        R"({"type":"object","properties":{"answer":{"type":"string"},"direct":{"type":"boolean"},"actions":{"type":"array","items":{"type":"object","properties":{)"
        R"("type":{"type":"string","enum":["remove","set","filament","rotate","scale","move","copy","orient","arrange","slice","profile","pause","swap","plate","bed"]},)"
        R"("objects":{"type":"array","items":{"type":"integer"}},"parts":{"type":"array","items":{"type":"integer"}},)"
        R"("setting":{"type":"string"},"value":{"type":"string"},"x":{"type":"number"},"y":{"type":"number"},"z":{"type":"number"},"variant":{"type":"integer"}},)"
        R"("required":["type","objects","parts","setting","value","x","y","z","variant"],"additionalProperties":false}}},)"
        R"("required":["answer","direct","actions"],"additionalProperties":false})";
};

// Whether the question itself orders an action of this type. Actions are only carried out without a
// confirmation if this holds, so a name in a project cannot talk a provider into it.
inline bool asks_for(const std::string &type, const std::string &question)
{
    static const std::vector<std::string> remove_starts = {"verwijder", "schrap", "delete", "remove"};
    static const std::vector<std::string> remove_words  = {"weg", "weghalen", "wegdoen", "weggooien", "wis", "eraf"};
    static const std::vector<std::string> compare_starts = {"vergelijk", "compar", "sneller", "snelst", "zuinig", "verschil", "faster", "difference"};
    static const std::vector<std::string> change_words  = {
        "open", "ga", "pauzeer", "pauzeren", "wissel", "wisselen", "kies", "voeg", "toevoegen", "pause", "switch", "select", "add",
        "zet", "zetten", "stel", "instellen", "maak", "maken", "verander", "veranderen", "wijzig", "wijzigen", "pas", "aanpassen", "verhoog", "verhogen",
        "verlaag", "verlagen", "gebruik", "geef", "schakel", "activeer", "doe", "draai", "draaien", "roteer", "roteren", "kantel", "kantelen", "schaal",
        "schalen", "vergroot", "vergroten", "verklein", "verkleinen", "verplaats", "verplaatsen", "schuif", "schuiven", "leg", "leggen", "kopieer",
        "kopi\xC3\xABren", "kopieren", "dupliceer", "dupliceren", "orienteer", "ori\xC3\xABnteer", "orienteren", "ori\xC3\xABnteren", "rangschik", "rangschikken",
        "schik", "schikken", "orden", "ordenen", "verdeel", "slice", "slicen",
        "set", "make", "change", "increase", "decrease", "lower", "raise", "reduce", "use", "turn", "enable", "disable", "rotate", "scale", "resize",
        "move", "copy", "duplicate", "orient", "arrange"};
    auto starts = [](const std::string &word, const std::vector<std::string> &list) {
        return std::any_of(list.begin(), list.end(), [&word](const std::string &start) { return word.rfind(start, 0) == 0; });
    };
    auto listed = [](const std::string &word, const std::vector<std::string> &list) { return std::find(list.begin(), list.end(), word) != list.end(); };
    std::string word;
    for (char c : question + " ") {
        // Not tolower(): in some locales that damages the bytes of UTF-8.
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if ((c >= 'a' && c <= 'z') || (unsigned char) c >= 128) { word += c; continue; }
        // A pause or filament change can be taken away as well.
        if ((type == "remove" || type == "pause" || type == "swap") && (starts(word, remove_starts) || listed(word, remove_words))) return true;
        if (type == "compare" ? starts(word, compare_starts) : type != "remove" && listed(word, change_words)) return true;
        word.clear();
    }
    return false;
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

// Reduces whatever a provider returned to {"answer":string,"direct":bool,"actions":[...]}, in which every
// action has exactly the fields of the contract. "direct" means that the provider had no doubt about it.
// Every provider goes through here. Whether an action makes sense for the project is checked by the app.
inline AssistantReply normalize_assistant_reply(const nlohmann::json &raw)
{
    using Json = nlohmann::json;
    const AssistantReply invalid = AssistantReply::failure("Geen geldig antwoord ontvangen. Stel de vraag opnieuw.");
    if (!raw.is_object()) return invalid;
    const auto answer = raw.find("answer"), actions = raw.find("actions");
    if (answer == raw.end() || actions == raw.end() || !answer->is_string() || !actions->is_array() || actions->size() > 40) return invalid;
    const std::string text = answer->get<std::string>();
    if (text.empty() || text.size() > 32768) return invalid;

    static const std::vector<std::string> types = {"remove", "set", "filament", "rotate", "scale", "move", "copy", "orient", "arrange", "slice", "profile", "pause", "swap", "plate", "bed"};
    Json clean = Json::array();
    for (const auto &action : *actions) {
        if (!action.is_object()) return invalid;
        Json row;
        for (const char *key : {"type", "setting", "value"}) {
            const auto field = action.find(key);
            if (field == action.end() || !field->is_string() || field->get_ref<const std::string &>().size() > 120) return invalid;
            row[key] = *field;
        }
        if (std::find(types.begin(), types.end(), row["type"].get<std::string>()) == types.end()) return invalid;
        for (const char *key : {"x", "y", "z"}) {
            const auto field = action.find(key);
            if (field == action.end() || !field->is_number()) return invalid;
            const double number = field->get<double>();
            if (!std::isfinite(number) || std::abs(number) > 100000) return invalid;
            row[key] = number;
        }
        const auto variant = action.find("variant");
        if (variant == action.end() || !variant->is_number_integer() || *variant < 0 || *variant > 4) return invalid;
        row["variant"] = variant->get<int>();
        for (const char *key : {"objects", "parts"}) {
            const auto field = action.find(key);
            if (field == action.end() || !field->is_array() || field->size() > 1000) return invalid;
            std::vector<int> indices;
            for (const auto &index : *field) {
                if (!index.is_number_integer() || index.get<long long>() < 0 || index.get<long long>() > 1000000) return invalid;
                indices.push_back(index.get<int>());
            }
            std::sort(indices.begin(), indices.end());
            indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
            row[key] = indices;
        }
        clean.push_back(row);
    }
    AssistantReply reply;
    reply.content = {{"answer", text}, {"direct", !clean.empty() && raw.value("direct", Json()) == true}, {"actions", clean}};
    return reply;
}

}} // namespace Slic3r::GUI
