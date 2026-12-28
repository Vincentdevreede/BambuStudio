#pragma once
// Provider-neutral contract of the assistant panel. Free of wxWidgets and slicer types, so the
// provider layer can be tested on its own (tests/assistant_provider).
#include <nlohmann/json.hpp>
#include <algorithm>
#include <string>
#include <vector>

namespace Slic3r { namespace GUI {

struct AssistantReply
{
    nlohmann::json content; // normalized, see normalize_assistant_reply()
    std::string    error;   // user-facing text, empty on success
};

// The whole lifecycle runs on the GUI thread and never blocks on the provider. A provider only
// returns text and part indices; it has no access to the model and cannot change anything.
class AssistantProvider
{
public:
    enum class State { Idle, Running, Finished };

    virtual ~AssistantProvider() = default;
    virtual const char *name() const = 0;
    // Returns a user-facing error, or an empty string when the request is on its way.
    virtual std::string    start(const std::string &instructions, const std::string &data) = 0;
    virtual State          poll()   = 0;
    virtual AssistantReply take()   = 0; // valid once poll() returned Finished
    virtual void           cancel() = 0; // also removes everything the request left on disk

    static constexpr const char *contract =
        R"({"type":"object","properties":{"answer":{"type":"string"},"object_index":{"type":"integer"},"remove_parts":{"type":"array","items":{"type":"integer"}}},"required":["answer","object_index","remove_parts"],"additionalProperties":false})";
};

// Reduces whatever a provider returned to {"answer":string,"object_index":int,"remove_parts":[int]}.
// Every provider goes through here. Whether the indices make sense for the model is checked by the panel.
inline AssistantReply normalize_assistant_reply(const nlohmann::json &raw)
{
    const AssistantReply invalid{nullptr, "Geen geldig antwoord ontvangen. Stel de vraag opnieuw."};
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
    return {{{"answer", text}, {"object_index", indices.empty() ? -1 : object->get<int>()}, {"remove_parts", indices}}, {}};
}

}} // namespace Slic3r::GUI
