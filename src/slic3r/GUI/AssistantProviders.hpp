#pragma once
// The supported assistants. A new provider needs an adapter and one line in assistant_providers().
#include "AssistantCli.hpp"
#include <appmodel.h>
#include <functional>
#include <memory>

namespace Slic3r { namespace GUI {

class CodexCliProvider final : public CliAssistantProvider
{
public:
    using CliAssistantProvider::CliAssistantProvider;
    const char *name() const override { return "Codex"; }

protected:
    std::wstring executable() const override { return L"codex.exe"; }
    Args         environment_keys() const override { return {L"CODEX_HOME"}; }
    std::string  install_hint() const override
    {
        return "Installeer Codex en voer in een terminal 'codex login' uit met je ChatGPT-abonnement.";
    }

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
                paths.push_back(std::wstring(folder) + L"\\app\\resources\\codex.exe");
        }
        return paths;
    }

    size_t checks() const override { return 2; }
    Args   check_args(size_t index) const override { return index == 0 ? Args{L"login", L"status"} : Args{L"features", L"list"}; }

    std::string check(size_t index, const Output &result) override
    {
        if (index == 0) {
            const std::string text = result.err + result.out;
            if (result.code == 0 && text.find("ChatGPT") != std::string::npos) return {};
            if (result.code == 0 && text.find("Logged in") != std::string::npos)
                return "Codex is aangemeld met een API-key. De assistent gebruikt alleen je abonnement. Voer 'codex login' uit met ChatGPT.";
            return "Niet aangemeld bij Codex. " + install_hint();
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
            if (std::find(unwanted.begin(), unwanted.end(), feature) != unwanted.end()) m_disable.push_back(widen(feature));
        }
        // Fail closed: without this list the tools would stay available to the model.
        if (result.code != 0 || std::find(m_disable.begin(), m_disable.end(), L"shell_tool") == m_disable.end())
            return "Deze versie van de Codex CLI wordt niet ondersteund. Werk de CLI bij.";
        return {};
    }

    Args ask_args() const override
    {
        Args args{L"exec", L"--ignore-user-config", L"--ignore-rules", L"--ephemeral", L"--skip-git-repo-check", L"--sandbox", L"read-only",
                  L"--web-search", L"disabled", L"--no-subagents", L"--output-schema", file(L"schema.json"), L"-o", file(L"reply.json")};
        for (const auto &feature : m_disable) {
            args.push_back(L"--disable");
            args.push_back(feature);
        }
        args.push_back(L"-");
        return args;
    }

    std::string request(const std::string &instructions, const std::string &data) const override { return instructions + "\n" + data; }

    AssistantReply answer(const Output &result) const override
    {
        if (result.code != 0) return {nullptr, describe_failure(result)};
        return normalize_assistant_reply(parse(read(file(L"reply.json"))));
    }

private:
    Args m_disable;
};

class ClaudeCliProvider final : public CliAssistantProvider
{
public:
    using CliAssistantProvider::CliAssistantProvider;
    const char *name() const override { return "Claude"; }

protected:
    std::wstring executable() const override { return L"claude.exe"; }
    Args         environment_keys() const override { return {L"CLAUDE_CONFIG_DIR", L"CLAUDE_CODE_GIT_BASH_PATH"}; }
    Args         locations() const override { return {environment(L"USERPROFILE") + L"\\.local\\bin\\claude.exe"}; }
    std::string  install_hint() const override
    {
        return "Installeer Claude Code en voer in een terminal 'claude auth login' uit met je Claude-abonnement.";
    }

    size_t checks() const override { return 1; }
    Args   check_args(size_t) const override { return {L"auth", L"status"}; }

    std::string check(size_t, const Output &result) override
    {
        const auto status = parse(result.out);
        if (!status.is_object() || !status.contains("loggedIn"))
            return "Deze versie van de Claude CLI wordt niet ondersteund. Werk de CLI bij.";
        if (status["loggedIn"] != true) return "Niet aangemeld bij Claude. " + install_hint();
        auto is = [&status](const char *key, const char *value) { return status.contains(key) && status[key] == value; };
        if (!is("authMethod", "claude.ai") || !is("apiProvider", "firstParty"))
            return "Claude is aangemeld met een API-key of externe provider. De assistent gebruikt alleen je abonnement. "
                   "Voer 'claude auth login' uit en kies je Claude-abonnement.";
        return {};
    }

    // No built-in tools, no MCP servers, and no user settings, hooks, skills or CLAUDE.md files.
    // --bare is not an option: it ignores the subscription login.
    Args ask_args() const override
    {
        return {L"-p", L"--output-format", L"json", L"--json-schema", widen(contract), L"--tools", L"", L"--restricted", L"--safe-mode",
                L"--strict-mcp-config", L"--disable-slash-commands", L"--no-session-persistence", L"--system-prompt", widen(instructions())};
    }

    std::string request(const std::string &, const std::string &data) const override { return data; }

    AssistantReply answer(const Output &result) const override
    {
        const auto envelope = parse(result.out);
        if (!envelope.is_object()) {
            if (result.code != 0) return {nullptr, describe_failure(result)};
            return normalize_assistant_reply(nullptr);
        }
        // An API error still has subtype "success"; is_error is the field to trust.
        if (result.code != 0 || !envelope.contains("is_error") || envelope["is_error"] != false) {
            Output failure{result.code, {}, {}};
            for (const char *key : {"api_error", "api_error_status", "result"})
                if (envelope.contains(key)) failure.err += "error: " + envelope[key].dump() + "\n";
            return {nullptr, describe_failure(failure)};
        }
        return normalize_assistant_reply(envelope.contains("structured_output") ? envelope["structured_output"] : nlohmann::json());
    }
};

struct AssistantProviderEntry
{
    const char *id; // stored in the configuration
    const char *name;
    std::function<std::unique_ptr<AssistantProvider>(std::wstring configured_path)> create;
};

inline const std::vector<AssistantProviderEntry> &assistant_providers()
{
    static const std::vector<AssistantProviderEntry> entries = {
        {"claude", "Claude", [](std::wstring path) { return std::make_unique<ClaudeCliProvider>(std::move(path)); }},
        {"codex", "Codex", [](std::wstring path) { return std::make_unique<CodexCliProvider>(std::move(path)); }},
    };
    return entries;
}

}} // namespace Slic3r::GUI
