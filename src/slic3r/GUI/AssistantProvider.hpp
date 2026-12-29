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
// confirmation if this holds, so a name in a project cannot talk a provider into it. Every type has its own
// verbs. A general verb such as "zet" or "make" only counts together with a word for what it is about;
// topics adds such words, for example the name of the setting. When in doubt the user just has to confirm.
inline bool asks_for(const std::string &type, const std::string &question, const std::vector<std::string> &topics = {})
{
    using Words = std::vector<std::string>;
    struct Order { Words verbs, about; };
    static const Words general = {
        "zet", "zetten", "stel", "instellen", "maak", "maken", "verander", "veranderen", "wijzig", "wijzigen", "pas", "aanpassen", "verhoog", "verhogen",
        "verlaag", "verlagen", "vergroot", "vergroten", "verklein", "verkleinen", "gebruik", "gebruiken", "geef", "schakel", "activeer", "doe", "kies",
        "voeg", "toevoegen", "wissel", "wisselen", "leg", "leggen", "ga", "open", "set", "make", "change", "increase", "decrease", "lower", "raise",
        "reduce", "use", "turn", "enable", "disable", "switch", "select", "add", "put", "give", "go"};
    static const Words removes   = {"weg", "weghalen", "wegdoen", "weggooien", "wis", "eraf"};
    static const Words remove_starts = {"verwijder", "schrap", "delete", "remove"};
    static const Words compares  = {"vergelijk", "compar", "sneller", "snelst", "zuinig", "verschil", "faster", "difference"};
    static const Words asking    = {"welk", "welke", "wat", "waar", "waarom", "waardoor", "wanneer", "hoe", "hoeveel", "hoelang", "wie",
                                    "which", "what", "where", "why", "when", "how", "who"};
    static const Words asking_first = {"is", "zijn", "was", "heeft", "hebben", "moet", "moeten", "does", "did", "are", "has", "have", "should"};
    static const Words may       = {"kan", "mag", "zou", "zal", "can", "may", "do", "shall"};
    static const Words subjects  = {"ik", "we", "wij", "dit", "dat", "het", "er", "i", "this", "that", "it", "the"};
    static const Words fillers   = {"en", "maar", "ok", "oke", "dus", "hoi", "hallo", "and", "but", "so", "hi", "hey"};
    static const Words colours   = {"kleur", "color", "colour", "rood", "rode", "blauw", "groen", "geel", "gele", "zwart", "wit", "witte", "grijs", "grijze", "oranje",
                                    "paars", "paarse", "roze", "bruin", "red", "blue", "green", "yellow", "black", "white", "grey", "gray", "orange", "purple", "pink", "brown"};
    static const std::map<std::string, Order> orders = {
        {"set",      {{}, {}}},
        {"filament", {{"kleur", "verf"}, {"filament", "slot"}}}, // and the colours
        {"profile",  {{}, {"profiel", "profile", "procesprofiel", "preset", "materiaal", "material", "filament", "pla", "petg", "abs", "asa", "tpu", "pa", "pc", "pva", "matte", "basic", "silk", "standard"}}},
        {"bed",      {{}, {"plaat", "printplaat", "bouwplaat", "plate", "pei"}}},
        {"plate",    {{}, {"printbed", "printbedden", "bed", "plate", "plates", "plaat"}}}, // and the verbs of move
        {"rotate",   {{"draai", "draaien", "roteer", "roteren", "kantel", "kantelen", "rotate", "flip"}, {"kwartslag", "graden", "degrees", "ondersteboven", "kop", "rechtop", "plat", "upside", "upright", "flat"}}},
        {"scale",    {{"schaal", "schalen", "scale", "resize", "enlarge", "shrink"}, {"groter", "kleiner", "hoger", "lager", "breder", "smaller", "langer", "hoog", "breed", "lang", "maat", "formaat", "bigger", "larger", "taller", "wider", "size"}}},
        {"move",     {{"verplaats", "verplaatsen", "schuif", "schuiven", "move"}, {"links", "rechts", "voren", "achteren", "midden", "left", "right", "front", "back", "middle", "center", "centre"}}},
        {"copy",     {{"kopieer", "kopi\xC3\xABren", "kopieren", "dupliceer", "dupliceren", "copy", "duplicate"}, {"kopie", "kopie\xC3\xABn", "kopieen", "exemplaar", "exemplaren", "copies"}}},
        {"orient",   {{"orienteer", "ori\xC3\xABnteer", "orienteren", "ori\xC3\xABnteren", "orient"}, {"ligging", "orientatie", "ori\xC3\xABntatie", "plat", "orientation", "flat"}}},
        {"arrange",  {{"schik", "schikken", "rangschik", "rangschikken", "orden", "ordenen", "verdeel", "verdelen", "arrange"}, {"geschikt", "netjes", "arranged"}}},
        {"slice",    {{"slice", "slicen", "slicet", "reslice"}, {}}},
        {"pause",    {{"pauzeer", "pauzeren", "pause"}, {"pauze", "pauzes", "pauses"}}},
        {"swap",     {{"wissel", "wisselen", "switch", "swap"}, {"filament", "filamentwissel", "kleurwissel"}}}}; // and the colours

    auto listed = [](const std::string &word, const Words &list) { return std::find(list.begin(), list.end(), word) != list.end(); };
    auto starts = [](const std::string &word, const Words &list) {
        return std::any_of(list.begin(), list.end(), [&word](const std::string &start) { return word.rfind(start, 0) == 0; });
    };
    auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 'a' - 'A') : c; }; // not tolower(): in some locales that damages the bytes of UTF-8
    // "wand" also means "wanden", and "laag" the "laaghoogte".
    auto same = [](const std::string &a, const std::string &b) { return a == b || (std::min(a.size(), b.size()) >= 4 && (a.rfind(b, 0) == 0 || b.rfind(a, 0) == 0)); };
    const bool takes_away = type == "pause" || type == "swap";
    const auto order      = orders.find(type);
    const bool coloured   = type == "filament" || type == "swap";

    Words      sentence;
    auto       ordered = [&]() {
        if (type == "compare") return std::any_of(sentence.begin(), sentence.end(), [&](const std::string &word) { return starts(word, compares); });
        while (!sentence.empty() && listed(sentence[0], fillers)) sentence.erase(sentence.begin());
        if (sentence.empty() || listed(sentence[0], asking_first) || (sentence.size() > 1 && listed(sentence[0], may) && listed(sentence[1], subjects))) return false;
        bool verb = false, about = false, own = false, other = false;
        for (const auto &word : sentence) {
            const bool away  = starts(word, remove_starts) || listed(word, removes);
            const bool known = away || listed(word, general) || std::any_of(orders.begin(), orders.end(), [&](const auto &entry) { return listed(word, entry.second.verbs); });
            if (!verb && listed(word, asking)) return false; // "welke laaghoogte gebruik ik" orders nothing
            verb |= known;
            if (type == "remove") {
                own |= away;
                // Taking away one of these is not about an object.
                other |= starts(word, {"pauz", "paus", "filamentwissel", "kleurwissel", "support", "ondersteuning", "brim", "skirt", "raft", "instelling", "setting"});
                continue;
            }
            if (order == orders.end()) continue;
            if (listed(word, order->second.verbs)) return true;
            own |= listed(word, general) || (takes_away && away) || (type == "plate" && listed(word, orders.at("move").verbs));
            if (known) continue;
            about |= listed(word, order->second.about) || (coloured && listed(word, colours)) || std::any_of(topics.begin(), topics.end(), [&](const std::string &topic) { return same(word, topic); });
        }
        return type == "remove" ? own && !other : own && about;
    };
    std::string word;
    for (size_t i = 0; i <= question.size(); ++i) {
        const char c = i < question.size() ? lower(question[i]) : '\n';
        if ((c >= 'a' && c <= 'z') || (unsigned char) c >= 128) { word += c; continue; }
        if (!word.empty()) sentence.push_back(word);
        word.clear();
        // The point in "0.2 mm" does not end a sentence.
        const bool end = c == '\n' || c == '?' || c == '!' || c == ';' || (c == '.' && (i + 1 >= question.size() || question[i + 1] == ' ' || question[i + 1] == '\n'));
        if (!end) continue;
        if (ordered()) return true;
        sentence.clear();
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
    const AssistantReply invalid = AssistantReply::failure(assistant_text("No valid answer was received. Please ask again."));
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
