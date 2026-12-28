#pragma once
// Provider-neutral contract of the assistant panel. Free of wxWidgets and slicer types, so the
// provider layer can be tested on its own (tests/assistant_provider).
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cstring>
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
// returns text and part indices; it has no access to the model and cannot change anything.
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
        R"({"type":"object","properties":{"answer":{"type":"string"},"object_index":{"type":"integer"},"remove_parts":{"type":"array","items":{"type":"integer"}},"direct":{"type":"boolean"}},"required":["answer","object_index","remove_parts","direct"],"additionalProperties":false})";
};

// Whether the user asks for a removal in so many words. Parts are only removed without a confirmation if
// this holds as well, so a name in a project cannot talk a provider into it.
inline bool asks_to_remove(const std::string &question)
{
    std::string word;
    for (char c : question + " ") {
        if (isalpha((unsigned char) c)) { word += char(tolower((unsigned char) c)); continue; }
        for (const char *start : {"verwijder", "schrap", "delete", "remove"})
            if (word.rfind(start, 0) == 0) return true;
        for (const char *whole : {"weg", "weghalen", "wegdoen", "weggooien", "wis", "eraf"})
            if (word == whole) return true;
        word.clear();
    }
    return false;
}

// Reduces whatever a provider returned to {"answer":string,"object_index":int,"remove_parts":[int],"direct":bool}.
// "direct" means that the provider had no doubt about what to remove.
// Every provider goes through here. Whether the indices make sense for the model is checked by the panel.
inline AssistantReply normalize_assistant_reply(const nlohmann::json &raw)
{
    const AssistantReply invalid = AssistantReply::failure("Geen geldig antwoord ontvangen. Stel de vraag opnieuw.");
    if (!raw.is_object()) return invalid;
    const auto answer = raw.find("answer"), object = raw.find("object_index"), parts = raw.find("remove_parts");
    if (answer == raw.end() || object == raw.end() || parts == raw.end()) return invalid;
    if (!answer->is_string() || !object->is_number_integer() || !parts->is_array()) return invalid;

    static constexpr long long max_index = 1000000;
    auto valid_index = [](const nlohmann::json &v) {
        return v.is_number_integer() && v.get<long long>() >= 0 && v.get<long long>() <= max_index;
    };
    std::vector<int> indices;
    for (const auto &part : *parts) {
        if (!valid_index(part)) return invalid;
        indices.push_back(part.get<int>());
    }
    std::sort(indices.begin(), indices.end());
    indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
    if (!indices.empty() && !valid_index(*object)) return invalid;

    const std::string text = answer->get<std::string>();
    if (text.empty() || text.size() > 32768) return invalid;
    AssistantReply reply;
    reply.content = {{"answer", text}, {"object_index", indices.empty() ? -1 : object->get<int>()}, {"remove_parts", indices},
                     {"direct", !indices.empty() && raw.value("direct", nlohmann::json()) == true}};
    return reply;
}

}} // namespace Slic3r::GUI
