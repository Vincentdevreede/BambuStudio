#pragma once
// Provider-neutral contract of the assistant panel. Free of wxWidgets and slicer types, so the
// provider layer can be tested on its own (tests/assistant_provider).
#include "AssistantWords.hpp"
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
    // photo: the bytes of a JPEG that goes along with this question only, or empty.
    virtual void start(const std::string &instructions, const std::string &data, const AssistantOptions &options, const std::string &photo = {}) = 0;
    // Checks installation and login and collects models(). Sends no question and no project data.
    virtual void probe() = 0;
    virtual std::vector<AssistantModel> models() const = 0;
    virtual State          poll()   = 0;
    virtual AssistantReply take()   = 0; // valid once poll() returned Finished
    virtual void           cancel() = 0; // also removes everything the request left on disk

    static constexpr const char *contract =
        R"({"type":"object","properties":{"answer":{"type":"string"},"direct":{"type":"boolean"},"actions":{"type":"array","items":{"type":"object","properties":{)"
        R"("type":{"type":"string","enum":["remove","set","filament","rotate","scale","move","copy","orient","arrange","slice","profile","pause","swap","plate","bed","support","cut","mirror","rename","split","merge","range","text","shape","design","save","export"]},)"
        R"("objects":{"type":"array","items":{"type":"integer"}},"parts":{"type":"array","items":{"type":"integer"}},)"
        R"("setting":{"type":"string"},"value":{"type":"string"},"x":{"type":"number"},"y":{"type":"number"},"z":{"type":"number"},"variant":{"type":"integer"},)"
        R"("pieces":{"type":"array","items":{"type":"object","properties":{"shape":{"type":"string","enum":["box","cylinder","sphere","ring","outline","turned","text"]},"hole":{"type":"boolean"},"slot":{"type":"integer"},)"
        R"("size":{"type":"array","items":{"type":"number"}},"at":{"type":"array","items":{"type":"number"}},"turn":{"type":"array","items":{"type":"number"}},)"
        R"("taper":{"type":"number"},"corner":{"type":"number"},"round":{"type":"number"},"count":{"type":"integer"},"points":{"type":"array","items":{"type":"number"}},"smooth":{"type":"boolean"},"text":{"type":"string"}},)"
        R"("required":["shape","hole","slot","size","at","turn","taper","corner","round","count","points","smooth","text"],"additionalProperties":false}}},)"
        R"("required":["type","objects","parts","setting","value","x","y","z","variant","pieces"],"additionalProperties":false}}},)"
        R"("required":["answer","direct","actions"],"additionalProperties":false})";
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

// Lower case, and punctuation of other scripts as its ASCII counterpart. The C and C++ functions for this
// depend on the locale and damage UTF-8.
inline std::string plain_question(const std::string &text)
{
    std::string out;
    for (size_t i = 0; i < text.size();) {
        const unsigned char lead = text[i];
        const size_t        size = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
        uint32_t            code = size == 1 ? lead : lead & (0xFF >> (size + 1));
        if ((lead & 0xC0) == 0x80 || lead >= 0xF8 || i + size > text.size()) { out += ' '; ++i; continue; }
        for (size_t k = 1; k < size; ++k) code = (code << 6) | (text[i + k] & 0x3F);
        i += size;
        if (code >= 0xFF01 && code <= 0xFF5E) code -= 0xFEE0; // full width
        const bool pairs = (code >= 0x100 && code <= 0x12F) || (code >= 0x132 && code <= 0x137) || (code >= 0x14A && code <= 0x177) || (code >= 0x1A0 && code <= 0x1A5) ||
                           (code >= 0x1DE && code <= 0x233) || (code >= 0x460 && code <= 0x52F && code != 0x4C0) || (code >= 0x1E00 && code <= 0x1EFF);
        if ((code >= 'A' && code <= 'Z') || (code >= 0xC0 && code <= 0xDE && code != 0xD7) || (code >= 0x391 && code <= 0x3A9) || (code >= 0x410 && code <= 0x42F)) code += 32;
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
        else if (code == 0x3002) { out += ". "; continue; }                                   // full stop in Chinese and Japanese
        else if (code == 0x37E) code = '?';                                                   // Greek question mark
        else if (code == 0xA0 || code == 0xA1 || code == 0xAB || code == 0xB7 || code == 0xBB || code == 0xBF || (code >= 0x2000 && code <= 0x206F) || (code >= 0x3000 && code <= 0x3020)) code = ' ';
        if (code < 0x80) out += char(code);
        else if (code < 0x800) { out += char(0xC0 | (code >> 6)); out += char(0x80 | (code & 0x3F)); }
        else if (code < 0x10000) { out += char(0xE0 | (code >> 12)); out += char(0x80 | ((code >> 6) & 0x3F)); out += char(0x80 | (code & 0x3F)); }
        else out += ' '; // emoji and the like
    }
    return out;
}

// Whether a text that a provider wants to write is literally in the question. sentence: the letters of a part of
// the question, with a space around every word; the text has to start there.
inline bool quotes(const std::string &question, const std::string &sentence, const std::string &text)
{
    std::string plain = plain_question(text);
    plain.erase(0, plain.find_first_not_of(' '));
    plain.erase(plain.find_last_not_of(' ') + 1);
    if (plain.size() < 3) return false;
    auto part_of_word = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); };
    bool whole = false;
    for (size_t at = question.find(plain); at != std::string::npos && !whole; at = question.find(plain, at + 1)) {
        const size_t end = at + plain.size();
        whole = !(at > 0 && part_of_word(question[at - 1]) && part_of_word(plain.front())) && !(end < question.size() && part_of_word(question[end]) && part_of_word(plain.back()));
    }
    std::string first;
    for (char c : plain) {
        if ((c >= 'a' && c <= 'z') || (unsigned char) c >= 128) first += c;
        else if (!first.empty()) break;
    }
    return whole && sentence.find(" " + first) != std::string::npos;
}

// Whether this sentence orders an action, by the words of one language. The sentence has a space around every word.
inline bool asks_for(const AssistantWords &words, const std::string &type, const std::string &sentence, bool question, const std::vector<std::string> &topics, const std::string &setting)
{
    const auto &names = assistant_names();
    auto        any   = [&](const std::vector<std::string> &list) { return words.any(sentence, list); };
    // Chinese and Japanese share characters; only Japanese has kana.
    const bool kana = sentence.find("\xE3\x81") != std::string::npos || sentence.find("\xE3\x82") != std::string::npos || sentence.find("\xE3\x83") != std::string::npos;
    if (kana ? words.language.rfind("zh", 0) == 0 : words.language == "ja") return false;
    if (type == "compare") return any(words["compare"].words);
    const bool polite = any(words["polite"].words);
    if (any(words["asking"].words) || (!polite && (question || any(words["asks"].words)))) return false;
    const bool away = any(words["remove"].words);
    if (type == "remove") return away;

    // "No support in the hole" and "only support under the arm" need no verb.
    if (type == "support") return any(words["place"].words) || ((away || any(words["general"].words) || (!question && any(words["place"].about))) && (any(words["support"].words) || any(names["support"].words)));

    const auto &entry = words[type];
    if (any(entry.words)) return type != "swap" || any(entry.about) || any(words["colours"].words);
    bool about = any(entry.about) || any(names[type].about) || ((type == "filament" || type == "swap") && any(words["colours"].words));
    if (type == "cut" && (any(words["layer"].words) || any(names["layer"].words))) about = false; // "set the top layers to 5"
    if (type == "text") about = true; // the text itself, see below
    if (type == "set") {
        for (const char *group : {"infill", "wall", "support", "layer", "brim", "speed"})
            about |= setting.find(group) != std::string::npos && (any(words[group].words) || any(names[group].words));
        // The name of a setting may be inflected in the question, so its last letters do not count.
        // A verb in it, as in "Enable support", says nothing about what it is.
        about |= std::any_of(topics.begin(), topics.end(), [&](const std::string &topic) {
            if (words.spaced && words.any(" " + topic + " ", words["general"].words)) return false;
            size_t letters = 0, end = topic.size();
            for (unsigned char c : topic) letters += (c & 0xC0) != 0x80;
            for (size_t cut = !words.spaced || letters < 5 ? 0 : letters < 7 ? 1 : 2; cut > 0; --cut)
                do --end; while (end > 0 && ((unsigned char) topic[end] & 0xC0) == 0x80);
            return end > 0 && words.has(sentence, topic.substr(0, end));
        });
    }
    static const std::vector<std::string> removable = {"support", "brim", "raft", "skirt", "tower"}; // settings that can be "removed"
    const bool taken = away && (type == "pause" || type == "swap" || type == "cut" || (type == "set" && std::any_of(removable.begin(), removable.end(), [&](const std::string &part) { return setting.find(part) != std::string::npos; })));
    return about && (taken || any(words["general"].words) || (type == "plate" && any(words["move"].words)));
}

// Whether the sentence says, in the words of one language, that this must not happen: "do not remove the lid". When
// it is about something else in the same sentence, the user just has to confirm.
inline bool negates(const AssistantWords &words, const std::string &type, const std::string &sentence)
{
    if (type == "compare" || words.any(sentence, words["unless"].words)) return false;
    // "Don't put support there" is an order to keep support away, "don't remove the support" is not.
    if (type == "support") return words.any(sentence, words["not"].words) && words.any(sentence, words["remove"].words);
    const bool without = type == "set" || type == "pause" || type == "swap"; // "no brim" is an order
    return words.any(sentence, words["not"].words) || (!without && words.any(sentence, words["none"].words));
}

// Words that rule out an order whatever the language is, because a verb can mean something else in another
// language: a question word at the start or a longer question phrase, and for a removal a thing that is not an object.
inline bool rules_out(const std::string &type, const std::string &sentence)
{
    if (type == "compare") return false;
    // "Take 5 mm off the bottom" is cutting, but "remove the 10 mm cube" is not.
    // Next to a script without spaces it is "5mm", but the letters in "hammer" are no amount.
    auto millimetres = [&sentence]() {
        for (size_t at = sentence.find(" mm"); at != std::string::npos; at = sentence.find(" mm", at + 1))
            if (at + 3 < sentence.size() && (sentence[at + 3] == ' ' || (unsigned char) sentence[at + 3] >= 128)) return true;
        return false;
    };
    const bool amount = type == "remove" && (millimetres() || assistant_names().any(sentence, assistant_names()["mm"].words) || std::any_of(assistant_words().begin(), assistant_words().end(), [&sentence](const AssistantWords &words) { return words.any(sentence, words["mm"].words); }));
    if (amount && (assistant_names().any(sentence, assistant_names()["cut"].about) || assistant_names().any(sentence, assistant_names()["side"].words))) return true;
    for (const auto &words : assistant_words()) {
        if (type == "remove" && (words.any(sentence, words["keep"].words) || (amount && (words.any(sentence, words["cut"].about) || words.any(sentence, words["side"].words))))) return true;
        for (const auto &word : words["asking"].words)
            if (words.spaced && word.size() > 3 && word[0] != '^' && words.has(sentence, word.find(' ') < word.size() - 1 ? word : "^" + word)) return true;
    }
    const auto &names = assistant_names();
    return names.any(sentence, names["asking"].words) || (type == "remove" && names.any(sentence, names["keep"].words));
}

// Whether the question itself orders an action of this type. Actions are only carried out without a
// confirmation if this holds, so a name in a project cannot talk a provider into it. Every type has its own
// verbs. A general verb such as "zet" or "make" only counts together with a word for what it is about;
// topics adds such words, for example the name of the setting. When in doubt the user just has to confirm.
// Dutch and English are read here word by word, the other languages by the lists in AssistantWords.hpp.
inline bool asks_for(const std::string &type, const std::string &question, const std::vector<std::string> &topics = {}, const std::string &setting = {})
{
    using Words = std::vector<std::string>;
    struct Order { Words verbs, about; };
    static const Words general = {
        "zet", "zetten", "stel", "instellen", "maak", "maken", "verander", "veranderen", "wijzig", "wijzigen", "pas", "aanpassen", "verhoog", "verhogen",
        "verlaag", "verlagen", "vergroot", "vergroten", "verklein", "verkleinen", "gebruik", "gebruiken", "geef", "schakel", "activeer", "doe", "kies",
        "voeg", "toevoegen", "wissel", "wisselen", "leg", "leggen", "ga", "open", "set", "make", "change", "increase", "decrease", "lower", "raise",
        "reduce", "use", "turn", "enable", "disable", "switch", "select", "add", "put", "give", "go"};
    static const Words removes   = {"weg", "weghalen", "wegdoen", "weggooien", "wis", "eraf", "rid"};
    static const Words remove_starts = {"verwijder", "schrap", "delete", "remove"};
    static const Words done      = {"verwijderd", "verwijderde", "geschrapt", "geschrapte", "deleted", "removed"}; // "I already removed it" orders nothing
    static const Words compares  = {"vergelijk", "compar", "sneller", "snelst", "zuinig", "verschil", "faster", "difference"};
    static const Words asking    = {"welk", "welke", "wat", "waar", "waarom", "waardoor", "wanneer", "hoe", "hoeveel", "hoelang", "wie",
                                    "which", "what", "where", "why", "when", "how", "who"};
    static const Words asking_first = {"is", "zijn", "was", "past", "passen", "heeft", "hebben", "moet", "moeten", "does", "did", "are", "has", "have", "should"};
    static const Words may       = {"kan", "mag", "zou", "zal", "can", "may", "do", "shall", "will", "would"};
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
        {"cut",      {{"snijd", "snij", "snijden", "doorsnijden", "afsnijden", "zaag", "zagen", "doorzagen", "halveer", "halveren", "hak", "splits", "splitsen", "knip", "knippen", "losmaken", "opdelen", "scheid", "scheiden", "cut", "saw", "split", "halve", "chop", "separate"},
                      {"doormidden", "helften", "stukken", "snede", "snee", "onderste", "bovenste", "onderaan", "bovenaan", "onderkant", "bovenkant", "half", "halves", "pieces", "across", "bottom", "top"}}},
        {"support",  {{"ondersteun", "ondersteunen"}, {"support", "supports", "ondersteuning", "steun", "steunen", "blokkade", "blokkades", "supportblokken", "blockers", "enforcers"}}},
        {"mirror",   {{"spiegel", "spiegelen", "mirror"}, {"spiegelbeeld", "gespiegeld", "mirrored"}}},
        {"rename",   {{"hernoem", "hernoemen", "noem", "rename", "name", "call"}, {"naam", "name"}}},
        {"split",    {{"splits", "splitsen", "opsplitsen", "scheid", "scheiden", "losmaken", "opdelen", "split", "separate"}, {}}}, // or how the sentence ends
        {"merge",    {{"samenvoegen", "combineer", "combineren", "groepeer", "groeperen", "verenig", "merge", "combine", "assemble", "group", "join", "unite"}, {}}},
        {"text",     {{"graveer", "graveren", "schrijf", "engrave", "emboss", "write"}, {}}}, // and the text itself, see below
        {"shape",    {{"boor", "boren", "drill"}, {"gat", "gaten", "gaatje", "kubus", "blok", "blokje", "cilinder", "bol", "kegel", "ring", "zeshoek", "oog", "oogje", "ophangoog", "hole", "holes", "cube", "box", "block", "cylinder", "sphere", "ball", "cone", "hexagon", "loop", "eyelet"}}},
        {"pause",    {{"pauzeer", "pauzeren", "pause"}, {"pauze", "pauzes", "pauses"}}},
        {"swap",     {{"wissel", "wisselen", "switch", "swap"}, {"filament", "filamentwissel", "kleurwissel"}}}, // and the colours
        {"save",     {{"opslaan", "sla", "bewaar", "bewaren", "save"}, {}}},
        {"export",   {{"exporteer", "exporteren", "export"}, {}}}};

    auto listed = [](const std::string &word, const Words &list) { return std::find(list.begin(), list.end(), word) != list.end(); };
    auto starts = [](const std::string &word, const Words &list) {
        return std::any_of(list.begin(), list.end(), [&word](const std::string &start) { return word.rfind(start, 0) == 0; });
    };
    // "wand" also means "wanden", and "laag" the "laaghoogte".
    auto same = [](const std::string &a, const std::string &b) { return a == b || (std::min(a.size(), b.size()) >= 4 && (a.rfind(b, 0) == 0 || b.rfind(a, 0) == 0)); };
    static const Words no_or_only = {"geen", "alleen", "enkel", "nergens", "no", "only"}, please = {"graag", "aub", "alsjeblieft", "please"};
    static const Words makes      = {"genereer", "genereren", "generate", "houd", "vrijhouden", "keep", "blokkeer", "blokkeren", "block"}; // support
    const bool takes_away = type == "pause" || type == "swap" || type == "support" || type == "cut";
    const auto order      = orders.find(type);
    const bool coloured   = type == "filament" || type == "swap";

    Words      sentence;
    auto       ordered = [&](bool asked) {
        if (type == "compare") return std::any_of(sentence.begin(), sentence.end(), [&](const std::string &word) { return starts(word, compares); });
        while (!sentence.empty() && listed(sentence[0], fillers)) sentence.erase(sentence.begin());
        if (sentence.empty() || listed(sentence[0], asking_first) || (sentence.size() > 1 && listed(sentence[0], may) && listed(sentence[1], subjects))) return false;
        bool verb = false, about = false, own = false, other = false;
        // "Geen support in het gat" is an order without a verb, "ik zie geen support" is not.
        if (type == "support" && !asked) {
            auto has = [&](const Words &list) { return std::any_of(sentence.begin(), sentence.end(), [&](const std::string &word) { return listed(word, list); }); };
            own = listed(sentence[0], no_or_only) || (has(no_or_only) && has(please)) || (sentence.size() > 2 && listed(sentence[0], {"ik", "i"}) && listed(sentence[1], {"wil", "want"}));
        }
        // "Make them separate objects", but not "make the separate objects larger".
        if (type == "split" || type == "merge") {
            static const Words apart    = {"losse objecten", "aparte objecten", "afzonderlijke objecten", "losse onderdelen", "aparte onderdelen", "separate objects", "separate parts", "individual objects"};
            static const Words together = {"een object", "een geheel", "\xC3\xA9\xC3\xA9n object", "\xC3\xA9\xC3\xA9n geheel", "one object", "a single object"};
            std::string all;
            for (const auto &word : sentence)
                if (!listed(word, please) && word != "van") all += " " + word;
            auto ends = [&all](const std::string &end) { return all.size() > end.size() && all.compare(all.size() - end.size() - 1, end.size() + 1, " " + end) == 0; };
            const Words &closing = type == "split" ? apart : together;
            about = std::any_of(closing.begin(), closing.end(), ends) || (type == "merge" && listed("samen", sentence) && listed("voeg", sentence));
        }
        std::string before;
        const bool layers = type == "cut" && std::any_of(sentence.begin(), sentence.end(), [&](const std::string &word) { return starts(word, {"layer", "laag", "lagen", "shell", "surface", "oppervlak"}); });
        for (const auto &word : sentence) {
            // "The cable is cut" and "a separate part" order nothing.
            static const Words describes = {"is", "are", "was", "were", "the", "a", "an", "this", "that", "its"};
            const bool described = (listed(before, describes) && listed(word, {"cut", "separate", "split", "halve", "name", "group", "mirror", "call"})) ||
                                   (listed(before, {"de", "een", "deze", "die", "den", "der", "dem", "einen"}) && word == "spiegel");
            before = word;
            if (described) { // no verb here, but it can be what a verb is about: "change the name"
                about |= order != orders.end() && listed(word, order->second.about);
                continue;
            }
            const bool away  = (starts(word, remove_starts) || listed(word, removes)) && !listed(word, done);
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
            // "Save filament" and "the export failed" are no orders to open a file window: these verbs need what is saved.
            if (listed(word, order->second.verbs)) {
                static const Words saved = {"project", "projectbestand", "bestand", "bestanden", "file", "files", "werk", "work", "het", "dit", "it", "this", "alles", "everything",
                                            "model", "modellen", "models", "stl", "stls", "3mf", "gcode", "g", "slicebestand", "sliced"};
                if ((type != "save" && type != "export") || std::any_of(sentence.begin(), sentence.end(), [&](const std::string &one) { return listed(one, saved); })) return true;
                continue;
            }
            own |= listed(word, general) || (takes_away && away) || (type == "plate" && listed(word, orders.at("move").verbs)) || (type == "support" && listed(word, makes)) ||
                   (type == "cut" && (listed(word, orders.at("slice").verbs) || listed(word, orders.at("arrange").verbs)));
            if (known) continue;
            about |= (!layers && listed(word, order->second.about)) || (coloured && listed(word, colours)) || std::any_of(topics.begin(), topics.end(), [&](const std::string &topic) { return same(word, topic); });
        }
        return type == "remove" ? own && !other : own && (about || type == "text");
    };
    std::string       word, line = " ";
    const std::string text = plain_question(question);
    for (size_t i = 0; i <= text.size(); ++i) {
        const char c = i < text.size() ? text[i] : '\n';
        if ((c >= 'a' && c <= 'z') || (unsigned char) c >= 128) { word += c; continue; }
        if (!word.empty()) { sentence.push_back(word); line += word + " "; }
        word.clear();
        // The point in "0.2 mm" and in "the 2. plate", as some languages write it, does not end a sentence.
        const bool end = c == '\n' || c == '?' || c == '!' || c == ';' || (c == '.' && (i + 1 >= text.size() || text[i + 1] == '\n' || (text[i + 1] == ' ' && !(i > 0 && text[i - 1] >= '0' && text[i - 1] <= '9'))));
        if (!end || (c == '.' && i >= 6 && text.compare(i - 6, 6, "\xE0\xB8\xA1\xE0\xB8\xA1") == 0)) continue; // "mm." in Thai
        const auto &names   = assistant_names();
        const bool  removal = std::any_of(sentence.begin(), sentence.end(), [&](const std::string &one) { return starts(one, remove_starts) || listed(one, removes); });
        const std::string said = AssistantWords::without(line, names["aside"].words); // to look for "not" in
        const bool  not_so  = type != "compare" && (type != "support" || removal) && names.any(said, names["not"].words);
        bool        possible = line != " " && !not_so && !rules_out(type, line), order_found = false;
        // A text is only written without asking if the user literally gave it. A word such as "name" says too little.
        if (type == "text") possible = possible && std::any_of(topics.begin(), topics.end(), [&](const std::string &written) { return quotes(text, line, written); });
        // A verb of one language can be part of an ordinary word in another one, such as the Portuguese "tirar" in "tires".
        if (possible && !names.any(line, names["own"].words))
            for (const auto &words : assistant_words()) {
                const bool asked = c == '?' || (c == ';' && words.language == "el");
                if (asks_for(words, type, line, asked, topics, setting)) {
                    order_found = true;
                    // Related languages share verbs, but not the word for "not".
                    possible = possible && !negates(words, type, said);
                }
                // The language of the sentence may only know another order in it: "rotate the lid, but don't remove the base".
                if (possible && type != "support" && type != "compare" && words.any(said, words["not"].words) && !words.any(said, words["unless"].words))
                    for (const char *other : {"remove", "rotate", "scale", "move", "copy", "cut", "filament"})
                        possible = possible && !asks_for(words, other, line, asked, {}, {});
            }
        if (possible && (order_found || ((type == "support" || !negates(names, type, said)) && ordered(c == '?')))) return true;
        sentence.clear();
        line = " ";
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

// The pieces of a drawing, each with exactly the fields of the contract. Returns false if they cannot be used.
// total: how many pieces there are so far, copies included.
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
        row["text"] = piece.value("text", Json(""));
        if (!row["text"].is_string() || row["text"].get_ref<const std::string &>().size() > 120) return false;
        clean.push_back(row);
    }
    return total <= 400;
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

    static const std::vector<std::string> types = {"remove", "set", "filament", "rotate", "scale", "move", "copy", "orient", "arrange", "slice", "profile", "pause", "swap", "plate", "bed", "support", "cut", "mirror", "rename", "split", "merge", "range", "text", "shape", "design", "save", "export"};
    Json clean = Json::array();
    int  drawn = 0;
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
            if (key == std::string("objects") || row["type"] != "text" || !row["objects"].empty()) { // for a name plate these are the filaments of the letters and of the plate, in that order
                std::sort(indices.begin(), indices.end());
                indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
            }
            row[key] = indices;
        }
        if (row["type"] == "design" && !normalize_assistant_pieces(action.value("pieces", Json()), row["pieces"], drawn)) return invalid;
        clean.push_back(row);
    }
    AssistantReply reply;
    reply.content = {{"answer", text}, {"direct", !clean.empty() && raw.value("direct", Json()) == true}, {"actions", clean}};
    return reply;
}

}} // namespace Slic3r::GUI
