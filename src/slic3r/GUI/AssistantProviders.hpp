#pragma once
// The supported assistants. A new provider needs an adapter and one line in assistant_providers().
#include "AssistantCli.hpp"
#ifdef _WIN32
#include <appmodel.h>
#endif
#include <functional>
#include <memory>

namespace Slic3r { namespace GUI {

class CodexCliProvider final : public CliAssistantProvider
{
public:
    using CliAssistantProvider::CliAssistantProvider;
    const char *name() const override { return "Codex"; }
    std::vector<AssistantModel> models() const override { return m_models; }

protected:
    std::string  executable() const override { return "codex"; }
    Args         environment_keys() const override { return {"CODEX_HOME"}; }
    std::string  install_hint() const override
    {
        return assistant_text("Install Codex and run 'codex login' in a terminal with your ChatGPT subscription.");
    }

#ifdef _WIN32
    // The Store package changes its folder with every update, so ask Windows where it lives now.
    Args locations() const override
    {
        UINT32 count = 0, length = 0;
        if (GetPackagesByPackageFamily(L"OpenAI.Codex_2p2nqsd0c76g0", &count, nullptr, &length, nullptr) != ERROR_INSUFFICIENT_BUFFER)
            return {};
        std::vector<PWSTR>   names(count);
        std::vector<wchar_t> buffer(length);
        if (GetPackagesByPackageFamily(L"OpenAI.Codex_2p2nqsd0c76g0", &count, names.data(), &length, buffer.data()) != ERROR_SUCCESS)
            return {};
        Args paths;
        for (UINT32 i = 0; i < count; ++i) {
            wchar_t folder[MAX_PATH];
            UINT32  size = MAX_PATH;
            if (GetPackagePathByFullName(names[i], &size, folder) == ERROR_SUCCESS)
                paths.push_back(AssistantProcess::text(std::filesystem::path(folder) / "app" / "resources" / "codex.exe"));
        }
        return paths;
    }
#else
    Args locations() const override
    {
        Args paths = usual_places("codex");
#ifdef __APPLE__
        paths.push_back("/Applications/Codex.app/Contents/Resources/codex");
#endif
        return paths;
    }
#endif

    size_t checks() const override { return 2; }
    size_t probe_checks() const override { return 3; }
    Args   check_args(size_t index) const override
    {
        return index == 0 ? Args{"login", "status"} : index == 1 ? Args{"features", "list"} : Args{"debug", "models"};
    }

    AssistantReply check(size_t index, const Output &result) override
    {
        if (index == 0) {
            const std::string text = result.err + result.out;
            if (result.code == 0 && text.find("ChatGPT") != std::string::npos) return {};
            if (result.code == 0 && text.find("Logged in") != std::string::npos)
                return AssistantReply::failure(assistant_text("Codex is signed in with an API key. The assistant only uses your subscription. Run 'codex login' with ChatGPT."), AssistantProblem::NotSignedIn);
            return not_signed_in();
        }
        if (index == 2) {
            // Without a readable catalog only the default model and the one in use are offered.
            m_models.clear();
            const auto catalog = parse(result.out);
            if (result.code == 0 && catalog.is_object() && catalog.contains("models") && catalog["models"].is_array())
                for (const auto &entry : catalog["models"]) add_model(entry);
            return {};
        }
        // Codex refuses names it does not know, so only switch off what this version has.
        static const std::vector<std::string> unwanted = {
            "shell_tool", "unified_exec", "code_mode_host", "apps", "plugins", "remote_plugin", "hooks", "multi_agent", "goals",
            "browser_use", "browser_use_external", "computer_use", "in_app_browser", "image_generation", "view_image",
            "sleep_tool", "tool_suggest", "workspace_dependencies"};
        m_disable.clear();
        std::istringstream lines(result.out);
        for (std::string line; std::getline(lines, line);) {
            const std::string feature = line.substr(0, line.find(' '));
            if (std::find(unwanted.begin(), unwanted.end(), feature) != unwanted.end()) m_disable.push_back(feature);
        }
        // Fail closed: without this list the tools would stay available to the model.
        if (result.code != 0 || std::find(m_disable.begin(), m_disable.end(), "shell_tool") == m_disable.end())
            return unsupported();
        return {};
    }

    Args ask_args() const override
    {
        Args args{"exec"};
        if (!photo().empty()) args.insert(args.end(), {"--image", "photo.jpg"}); // in the workspace, where it runs; a comma in a full path would split it
        args.insert(args.end(), {"--ignore-user-config", "--ignore-rules", "--ephemeral", "--skip-git-repo-check", "--sandbox", "read-only",
                  "--web-search", "disabled", "--no-subagents", "--output-schema", file("schema.json"), "-o", file("reply.json")});
        for (const auto &feature : m_disable) {
            args.push_back("--disable");
            args.push_back(feature);
        }
        if (!options().model.empty()) args.insert(args.end(), {"--model", options().model});
        if (!options().effort.empty()) args.insert(args.end(), {"--effort", options().effort});
        args.push_back("-");
        return args;
    }

    std::string request(const std::string &instructions, const std::string &data) const override { return instructions + "\n" + data; }

    AssistantReply answer(const Output &result) const override
    {
        if (result.code != 0) return describe_failure(result);
        AssistantReply reply = normalize_assistant_reply(parse(read(AssistantProcess::path(file("reply.json")))));
        // The header of the log names the model, before any text of the request.
        std::istringstream lines(result.err);
        for (std::string line; reply.model.empty() && std::getline(lines, line);) {
            if (line.rfind("user", 0) == 0) break; // the request starts here
            if (line.rfind("model: ", 0) != 0) continue;
            line = line.substr(7, line.find_last_not_of("\r ") - 6);
            if (!is_assistant_option(line)) break;
            reply.model = line;
        }
        return reply;
    }

    // The app server is meant for programs like this one. It stops as soon as its input ends, also in the middle of a request.
    Args        measure_args() const override { return {"app-server"}; }
    std::string measure_feed() const override
    {
        const nlohmann::json hello = {{"id", 1}, {"method", "initialize"}, {"params", {{"clientInfo", {{"name", "assistant"}, {"title", "Assistant"}, {"version", "1"}}}}}};
        return hello.dump() + "\n{\"method\":\"initialized\"}\n{\"id\":2,\"method\":\"account/rateLimits/read\",\"params\":null}\n";
    }
    std::vector<AssistantLimit> read_limits(const std::string &out) const override
    {
        std::vector<AssistantLimit> limits;
        const auto message = find_line(out, [](const nlohmann::json &line) { return line.contains("id") && line["id"] == 2; });
        for (const char *key : {"primary", "secondary"}) {
            const auto limit = inside(message, {"result", "rateLimits", key});
            if (const auto used = inside(limit, {"usedPercent"}), minutes = inside(limit, {"windowDurationMins"}), resets = inside(limit, {"resetsAt"}); used.is_number() && minutes.is_number_integer())
                add_limit(limits, {minutes.get<int>(), used.get<double>(), resets.is_number_integer() ? resets.get<std::int64_t>() : 0, {}});
        }
        return limits;
    }

private:
    Args                        m_disable;
    std::vector<AssistantModel> m_models;

    void add_model(const nlohmann::json &entry)
    {
        auto text = [](const nlohmann::json &object, const char *key) {
            return object.is_object() && object.contains(key) && object[key].is_string() ? object[key].get<std::string>() : std::string();
        };
        AssistantModel model{text(entry, "slug"), text(entry, "display_name"), {}, {}};
        if (text(entry, "visibility") != "list" || !is_assistant_option(model.id)) return;
        if (model.label.empty() || model.label.size() > 40) model.label = model.id;
        if (entry.contains("supported_reasoning_levels") && entry["supported_reasoning_levels"].is_array())
            for (const auto &known : assistant_efforts())
                for (const auto &level : entry["supported_reasoning_levels"])
                    if (text(level, "effort") == known) model.efforts.push_back(known);
        m_models.push_back(model);
    }
};

class ClaudeCliProvider final : public CliAssistantProvider
{
public:
    using CliAssistantProvider::CliAssistantProvider;
    const char *name() const override { return "Claude"; }

    // Aliases, so they follow the newest version of each model.
    std::vector<AssistantModel> models() const override
    {
        return {{"opus", "Opus", assistant_efforts(), {}},
                {"sonnet", "Sonnet", assistant_efforts(), {}},
                {"haiku", assistant_text("Haiku (fastest)"), assistant_efforts(), {}},
                {"fable", assistant_text("Fable (may cost extra)"), assistant_efforts(),
                 assistant_text("Depending on your subscription, Fable can be charged as extra paid usage instead of counting towards your subscription limit. Claude Code does not ask for separate permission for that in the assistant.")}};
    }

protected:
    std::string  executable() const override { return "claude"; }
    Args         environment_keys() const override { return {"CLAUDE_CONFIG_DIR", "CLAUDE_CODE_GIT_BASH_PATH"}; }
    // An answer that does not fit the contract is written again, unseen, up to five times by default.
    std::map<std::string, std::string> environment_values() const override { return {{"MAX_STRUCTURED_OUTPUT_RETRIES", "2"}}; }
#ifdef _WIN32
    Args         locations() const override { return {AssistantProcess::variable("USERPROFILE") + "\\.local\\bin\\claude.exe"}; }
#else
    Args         locations() const override
    {
        Args paths = usual_places("claude");
        paths.push_back(AssistantProcess::variable("HOME") + "/.claude/local/claude");
        return paths;
    }
#endif
    std::string  install_hint() const override
    {
        return assistant_text("Install Claude Code and run 'claude auth login' in a terminal with your Claude subscription.");
    }

    size_t checks() const override { return 1; }
    Args   check_args(size_t) const override { return {"auth", "status"}; }

    AssistantReply check(size_t, const Output &result) override
    {
        const auto status = parse(result.out);
        if (!status.is_object() || !status.contains("loggedIn"))
            return unsupported();
        if (status["loggedIn"] != true) return not_signed_in();
        auto is = [&status](const char *key, const char *value) { return status.contains(key) && status[key] == value; };
        if (!is("authMethod", "claude.ai") || !is("apiProvider", "firstParty"))
            return AssistantReply::failure(assistant_text("Claude is signed in with an API key or external provider. The assistant only uses your subscription. Run 'claude auth login' and choose your Claude subscription."), AssistantProblem::NotSignedIn);
        return {};
    }

    // No built-in tools, no MCP servers, and no user settings, hooks, skills or CLAUDE.md files.
    // --bare is not an option: it ignores the subscription login.
    Args ask_args() const override
    {
        // A photo can only go along in the format for streams.
        Args args{"-p"};
        if (photo().empty()) args.insert(args.end(), {"--output-format", "json"});
        else args.insert(args.end(), {"--verbose", "--input-format", "stream-json", "--output-format", "stream-json"});
        // The instructions go in a file: a command line on Windows holds 32767 characters, and they alone come close to that.
        args.insert(args.end(), {"--json-schema", short_contract(), "--tools", "", "--restricted", "--safe-mode",
                "--strict-mcp-config", "--disable-slash-commands", "--no-session-persistence", "--system-prompt-file", file("instructions.txt")});
        if (!options().model.empty()) args.insert(args.end(), {"--model", options().model});
        if (!options().effort.empty()) args.insert(args.end(), {"--effort", options().effort});
        return args;
    }

    std::string request(const std::string &, const std::string &data) const override
    {
        if (photo().empty()) return data;
        const nlohmann::json image = {{"type", "image"}, {"source", {{"type", "base64"}, {"media_type", "image/jpeg"}, {"data", assistant_base64(photo())}}}};
        return nlohmann::json{{"type", "user"}, {"message", {{"role", "user"}, {"content", {image, {{"type", "text"}, {"text", data}}}}}}}.dump() + "\n";
    }

    // This command is answered by the tool itself. Slash commands have to stay on for it.
    Args measure_args() const override
    {
        return {"-p", "/usage", "--verbose", "--output-format", "stream-json", "--tools", "", "--restricted", "--safe-mode", "--strict-mcp-config", "--no-session-persistence"};
    }
    std::vector<AssistantLimit> read_limits(const std::string &out) const override
    {
        std::vector<AssistantLimit> limits;
        const auto message = find_line(out, [](const nlohmann::json &line) { return line.contains("usage_report"); });
        const auto list    = inside(message, {"usage_report", "rate_limits", "limits"});
        if (!list.is_array()) return limits;
        for (const auto &limit : list) {
            const auto group = inside(limit, {"group"}), used = inside(limit, {"percent"}), resets = inside(limit, {"resets_at"}), model = inside(limit, {"scope", "model", "display_name"});
            const int  minutes = group == "session" ? 300 : group == "weekly" ? 10080 : 0;
            if (!minutes || !used.is_number()) continue;
            // A limit for something else than one model would look like the general one.
            if (const auto scope = inside(limit, {"scope"}); !scope.is_null() && !model.is_string()) continue;
            add_limit(limits, {minutes, used.get<double>(), resets.is_string() ? utc_seconds(resets.get<std::string>()) : 0, model.is_string() ? model.get<std::string>() : std::string()});
        }
        return limits;
    }

    AssistantReply answer(const Output &result) const override
    {
        auto envelope = parse(photo().empty() ? result.out : std::string());
        // In a stream every line is a message, and one of the last is the result.
        std::istringstream lines(photo().empty() ? std::string() : result.out);
        for (std::string line; std::getline(lines, line);)
            if (const auto message = parse(line); message.is_object() && message.contains("type") && message["type"] == "result") envelope = message;
        if (!envelope.is_object()) {
            return result.code != 0 ? describe_failure(result) : normalize_assistant_reply(nullptr);
        }
        // An API error still has subtype "success"; is_error is the field to trust.
        if (result.code != 0 || !envelope.contains("is_error") || envelope["is_error"] != false) {
            Output failure{result.code, {}, {}};
            for (const char *key : {"api_error", "api_error_status", "result"})
                if (envelope.contains(key)) failure.err += "error: " + envelope[key].dump() + "\n";
            return describe_failure(failure);
        }
        AssistantReply reply = normalize_assistant_reply(envelope.contains("structured_output") ? envelope["structured_output"] : nlohmann::json());
        if (envelope.contains("modelUsage") && envelope["modelUsage"].is_object() && envelope["modelUsage"].size() == 1 &&
            is_assistant_option(envelope["modelUsage"].begin().key()))
            reply.model = envelope["modelUsage"].begin().key();
        return reply;
    }
};

struct AssistantProviderEntry
{
    const char *id; // stored in the configuration
    const char *name;
    std::function<std::unique_ptr<AssistantProvider>(std::string configured_path)> create;
};

inline const std::vector<AssistantProviderEntry> &assistant_providers()
{
    static const std::vector<AssistantProviderEntry> entries = {
        {"claude", "Claude", [](std::string path) { return std::make_unique<ClaudeCliProvider>(std::move(path)); }},
        {"codex", "Codex", [](std::string path) { return std::make_unique<CodexCliProvider>(std::move(path)); }},
    };
    return entries;
}

}} // namespace Slic3r::GUI
