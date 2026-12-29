#pragma once
// Runs an AI command line tool as an assistant provider (Windows only).
//
// Every request gets its own temporary directory, a filtered environment and a job object. The
// request travels through stdin, never through a shell or the command line.
#include "AssistantProvider.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <sstream>

namespace Slic3r { namespace GUI {

class CliAssistantProvider : public AssistantProvider
{
public:
    // configured_path is an optional absolute path that takes precedence over the known locations.
    explicit CliAssistantProvider(std::wstring configured_path) : m_configured(std::move(configured_path)) {}
    ~CliAssistantProvider() override { cancel(); }

    void set_timeout(ULONGLONG milliseconds) { m_timeout = milliseconds; }

    void start(const std::string &instructions, const std::string &data, const AssistantOptions &options, const std::string &photo = {}) override
    {
        for (const auto &option : {options.model, options.effort})
            if (!option.empty() && !is_assistant_option(option)) return finish(AssistantReply::failure(assistant_text("Invalid model choice.")));
        m_instructions = instructions;
        m_options      = options;
        m_photo        = photo;
        // Thinking harder takes longer.
        const ULONGLONG factor = options.effort == "xhigh" || options.effort == "max" ? 4 : options.effort == "high" ? 2 : 1;
        begin(false, m_timeout * factor, request(instructions, data));
    }

    void probe() override { begin(true, std::min<ULONGLONG>(m_timeout, 20000), {}); }

    State poll() override
    {
        if (m_finished) return State::Finished;
        if (!m_child) return State::Idle;
        if (WaitForSingleObject(m_child, 0) == WAIT_TIMEOUT) {
            if (GetTickCount64() - m_started > m_limit)
                finish(AssistantReply::failure(assistant_text("Time-out: no answer received from %s.", {name()})));
            return m_finished ? State::Finished : State::Running;
        }
        Output result;
        GetExitCodeProcess(m_child, &result.code);
        stop();
        result.out = read(file(L"stdout.txt"));
        result.err = read(file(L"stderr.txt"));
        if (asking())
            finish(answer(result));
        else if (auto failure = check(m_step++, result); !failure.error.empty())
            finish(failure);
        else if (m_probing && m_step == probe_checks())
            finish({}); // ready for use
        else if (!launch())
            finish(launch_failure());
        return m_finished ? State::Finished : State::Running;
    }

    AssistantReply take() override
    {
        AssistantReply reply = std::move(m_reply);
        cancel();
        return reply;
    }

    void cancel() override
    {
        stop();
        remove_workspace();
        m_finished = false;
        m_reply    = {};
    }

    // Quotes one argument the way CommandLineToArgvW and the C runtime read it back.
    static std::wstring quote(const std::wstring &arg)
    {
        std::wstring quoted = L"\"";
        size_t       slashes = 0;
        for (wchar_t c : arg) {
            if (c == L'\\') { ++slashes; continue; }
            quoted.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
            slashes = 0;
            quoted += c;
        }
        return quoted.append(slashes * 2, L'\\') + L"\"";
    }

    static std::wstring environment(const wchar_t *key)
    {
        std::wstring value(GetEnvironmentVariableW(key, nullptr, 0), L'\0');
        if (!value.empty()) value.resize(GetEnvironmentVariableW(key, &value[0], DWORD(value.size())));
        return value;
    }

    static constexpr const wchar_t *workspace_prefix = L"bambu-assistant-";

    // Exactly the names make_workspace() creates: prefix, process id, tick count, counter.
    static bool is_workspace_name(const std::wstring &name)
    {
        static const std::wregex pattern(std::wstring(workspace_prefix) + L"[0-9]+-[0-9]+-[0-9]+");
        return std::regex_match(name, pattern);
    }

protected:
    struct Output { DWORD code = 1; std::string out, err; };
    using Args = std::vector<std::wstring>;

    virtual std::wstring   executable() const   = 0; // file name, for example claude.exe
    virtual Args           locations() const    = 0; // absolute paths to try before PATH
    virtual Args           environment_keys() const = 0; // extra variables this tool needs
    virtual std::string    install_hint() const = 0;
    // Short calls that must succeed before the request itself is sent, such as a login check.
    virtual size_t         checks() const = 0;
    virtual size_t         probe_checks() const { return checks(); } // may add calls that only a probe needs
    virtual Args           check_args(size_t index) const = 0;
    virtual AssistantReply check(size_t index, const Output &result) = 0; // no error means success
    virtual Args           ask_args() const = 0;
    virtual AssistantReply answer(const Output &result) const = 0;
    virtual std::string    request(const std::string &instructions, const std::string &data) const = 0;

    std::wstring       file(const wchar_t *leaf) const { return (m_workspace / leaf).wstring(); }
    const std::string &instructions() const { return m_instructions; }
    const std::string &photo() const { return m_photo; } // also as photo.jpg in the workspace

    const AssistantOptions &options() const { return m_options; }

    AssistantReply not_signed_in() const
    {
        return AssistantReply::failure(assistant_text("Not signed in to %s. %s", {name(), install_hint()}), AssistantProblem::NotSignedIn);
    }
    AssistantReply unsupported() const
    {
        return AssistantReply::failure(assistant_text("This version of the %s CLI is not supported. Update the CLI.", {name()}));
    }

    static std::wstring widen(const std::string &utf8)
    {
        std::wstring wide(MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), &wide[0], int(wide.size()));
        return wide;
    }

    static std::string read(const std::wstring &path)
    {
        constexpr uintmax_t limit = 8 << 20; // the model catalog of Codex is close to 1 MB
        std::error_code error;
        const uintmax_t size = std::filesystem::file_size(path, error);
        if (error) return {};
        std::ifstream stream(std::filesystem::path(path), std::ios::binary);
        std::string   text(size_t(std::min(size, limit)), '\0');
        stream.read(&text[0], std::streamsize(text.size()));
        text.resize(size_t(stream.gcount()));
        return text;
    }

    static nlohmann::json parse(const std::string &text) { return nlohmann::json::parse(text, nullptr, false); }

    // The raw text may hold account details, so it only selects one of our own messages.
    AssistantReply describe_failure(const Output &result) const
    {
        // Only short error lines count: tools may echo the request, and model names are untrusted.
        std::string        text, line;
        std::istringstream lines(result.err + "\n" + result.out);
        while (std::getline(lines, line)) {
            std::transform(line.begin(), line.end(), line.begin(), [](unsigned char c) { return char(tolower(c)); });
            if (line.size() < 1000 && line.find("error") != std::string::npos) text += line + "\n";
        }
        auto mentions = [&text](std::initializer_list<const char *> words) {
            return std::any_of(words.begin(), words.end(), [&text](const char *word) { return text.find(word) != std::string::npos; });
        };
        const std::string tool = name();
        if (mentions({"unknown option", "unexpected argument", "unknown feature", "unknown configuration"}))
            return unsupported();
        if (mentions({"selected model", "model is not supported", "model_not_found"}))
            return AssistantReply::failure(assistant_text("The chosen model is not available for your account. Choose another model."));
        if (mentions({"not logged in", "unauthorized", "401", "authentication"})) return not_signed_in();
        if (mentions({"usage limit", "session limit", "weekly limit", "rate limit", "rate_limit", "429"}))
            return AssistantReply::failure(assistant_text("The usage limit of your %s subscription has been reached. Try again later.", {tool}));
        if (mentions({"network", "connection", "resolve", "offline", "enotfound", "stream disconnected"}))
            return AssistantReply::failure(assistant_text("No connection to %s. Check your internet connection.", {tool}));
        return AssistantReply::failure(assistant_text("%s could not answer the question (code %s).", {tool, std::to_string(result.code)}));
    }

private:
    std::filesystem::path m_workspace;
    std::wstring          m_configured, m_exe;
    std::string           m_instructions, m_photo;
    HANDLE                m_child = nullptr, m_job = nullptr;
    size_t                m_step = 0;
    ULONGLONG             m_started = 0, m_timeout = 180000, m_limit = 0;
    bool                  m_finished = false, m_probing = false;
    AssistantReply        m_reply;
    AssistantOptions      m_options;

    bool asking() const { return !m_probing && m_step == checks(); }

    AssistantReply launch_failure() const
    {
        return AssistantReply::failure(assistant_text("Cannot start the %s CLI. %s", {name(), install_hint()}), AssistantProblem::NotInstalled);
    }

    void begin(bool probing, ULONGLONG limit, const std::string &input)
    {
        cancel();
        m_probing = probing;
        m_limit   = limit;
        m_step    = 0;
        m_started = GetTickCount64();
        m_exe     = locate();
        if (m_exe.empty())
            finish(AssistantReply::failure(assistant_text("%s CLI not found. %s", {name(), install_hint()}), AssistantProblem::NotInstalled));
        else if (!make_workspace() || !write(file(L"request.txt"), input) || !write(file(L"schema.json"), contract) ||
                 (!probing && !m_photo.empty() && !write(file(L"photo.jpg"), m_photo)))
            finish(AssistantReply::failure(assistant_text("Cannot write temporary files.")));
        else if (!launch())
            finish(launch_failure());
    }

    // Only an absolute path to the expected program is ever started: no .cmd shims, no relative PATH entries.
    std::wstring locate() const
    {
        namespace fs = std::filesystem;
        const std::wstring expected = executable();
        Args candidates{m_configured};
        for (auto &path : locations()) candidates.push_back(path);
        const std::wstring path = environment(L"PATH");
        for (size_t begin = 0; begin < path.size();) {
            const size_t end = std::min(path.find(L';', begin), path.size());
            if (end > begin) candidates.push_back((fs::path(path.substr(begin, end - begin)) / expected).wstring());
            begin = end + 1;
        }
        for (const auto &candidate : candidates) {
            if (candidate.rfind(L"\\\\", 0) == 0) continue; // an unreachable network share would block the GUI
            const fs::path  exe(candidate);
            std::error_code error;
            if (exe.is_absolute() && _wcsicmp(exe.filename().c_str(), expected.c_str()) == 0 && fs::is_regular_file(exe, error))
                return candidate;
        }
        return {};
    }

    bool make_workspace()
    {
        namespace fs = std::filesystem;
        std::error_code error;
        const fs::path  temp = fs::temp_directory_path(error);
        if (error) return false;
        // Leftovers of a crash, checked once per run. Recent ones may belong to another running instance.
        static bool swept = false;
        const auto old = fs::file_time_type::clock::now() - std::chrono::hours(24);
        for (fs::directory_iterator it(temp, error), end; !swept && !error && it != end; it.increment(error)) {
            std::error_code ignored;
            if (is_workspace_name(it->path().filename().wstring()) && it->is_directory(ignored) && it->last_write_time(ignored) < old && !ignored)
                fs::remove_all(it->path(), ignored);
        }
        swept = true;
        static std::atomic<unsigned> counter{0};
        for (int attempt = 0; attempt < 10; ++attempt) {
            m_workspace = temp / (workspace_prefix + std::to_wstring(GetCurrentProcessId()) + L"-" +
                                  std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(counter++));
            error.clear();
            if (fs::create_directory(m_workspace, error)) return true;
        }
        m_workspace.clear();
        return false;
    }

    void remove_workspace()
    {
        if (m_workspace.empty()) return;
        // A process that was just terminated can hold its files for a moment.
        for (int attempt = 0; attempt < 20; ++attempt) {
            std::error_code error;
            std::filesystem::remove_all(m_workspace, error);
            if (!error) break;
            Sleep(10);
        }
        m_workspace.clear();
    }

    static bool write(const std::wstring &path, const std::string &bytes)
    {
        std::ofstream stream(std::filesystem::path(path), std::ios::binary);
        stream.write(bytes.data(), std::streamsize(bytes.size()));
        stream.close();
        return !stream.fail();
    }

    // An allow list: API keys and tokens of other programs never reach the tool, which also keeps
    // it from silently switching from the subscription to pay-per-use API billing.
    std::wstring environment_block() const
    {
        Args keys{L"SystemRoot", L"SystemDrive", L"windir", L"ComSpec", L"OS", L"PROCESSOR_ARCHITECTURE", L"NUMBER_OF_PROCESSORS",
                  L"USERPROFILE", L"HOMEDRIVE", L"HOMEPATH", L"USERNAME", L"USERDOMAIN", L"APPDATA", L"LOCALAPPDATA", L"ProgramData",
                  L"ProgramFiles", L"ProgramFiles(x86)", L"ProgramW6432", L"TEMP", L"TMP",
                  L"HTTP_PROXY", L"HTTPS_PROXY", L"ALL_PROXY", L"NO_PROXY", L"NODE_EXTRA_CA_CERTS", L"SSL_CERT_FILE"};
        for (auto &key : environment_keys()) keys.push_back(key);
        struct Less { bool operator()(const std::wstring &a, const std::wstring &b) const { return _wcsicmp(a.c_str(), b.c_str()) < 0; } };
        std::map<std::wstring, std::wstring, Less> values;
        for (const auto &key : keys)
            if (auto value = environment(key.c_str()); !value.empty()) values[key] = value;
        const std::wstring root = values[L"SystemRoot"];
        values[L"PATH"] = root + L"\\System32;" + root;
        std::wstring block;
        for (const auto &[key, value] : values) (block += key + L"=" + value) += L'\0';
        return block += L'\0';
    }

    bool launch()
    {
        std::wstring command = quote(m_exe);
        for (const auto &arg : asking() ? ask_args() : check_args(m_step)) command += L" " + quote(arg);

        SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
        const std::wstring  out = file(L"stdout.txt"), err = file(L"stderr.txt"), in = asking() ? file(L"request.txt") : L"NUL";
        // Only these three handles are inherited, never unrelated handles owned by the slicer.
        HANDLE handles[] = {CreateFileW(in.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr),
                            CreateFileW(out.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, 0, nullptr),
                            CreateFileW(err.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, 0, nullptr)};
        // The job takes the whole process tree down when we cancel, time out or crash.
        m_job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;

        STARTUPINFOEXW startup{};
        startup.StartupInfo.cb         = sizeof(startup);
        startup.StartupInfo.dwFlags    = STARTF_USESTDHANDLES;
        startup.StartupInfo.hStdInput  = handles[0];
        startup.StartupInfo.hStdOutput = handles[1];
        startup.StartupInfo.hStdError  = handles[2];
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 2, 0, &size);
        std::vector<unsigned char> storage(size);
        startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());

        PROCESS_INFORMATION process{};
        bool ok = m_job && SetInformationJobObject(m_job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) &&
                  std::none_of(std::begin(handles), std::end(handles), [](HANDLE h) { return h == INVALID_HANDLE_VALUE; });
        if (ok && InitializeProcThreadAttributeList(startup.lpAttributeList, 2, 0, &size)) {
            std::wstring environment = environment_block(), folder = m_workspace.wstring();
            ok = UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof(handles), nullptr, nullptr) &&
                 UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &m_job, sizeof(m_job), nullptr, nullptr) &&
                 CreateProcessW(m_exe.c_str(), &command[0], nullptr, nullptr, TRUE,
                                CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT, &environment[0], folder.c_str(),
                                &startup.StartupInfo, &process);
            DeleteProcThreadAttributeList(startup.lpAttributeList);
        } else
            ok = false;
        for (HANDLE handle : handles)
            if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
        if (!ok) {
            stop();
            return false;
        }
        CloseHandle(process.hThread);
        m_child = process.hProcess;
        return true;
    }

    void stop()
    {
        if (m_job) TerminateJobObject(m_job, 1);
        if (m_child) {
            WaitForSingleObject(m_child, 1000);
            CloseHandle(m_child);
        }
        if (m_job) CloseHandle(m_job);
        m_child = m_job = nullptr;
    }

    void finish(AssistantReply reply)
    {
        cancel();
        m_reply    = std::move(reply);
        m_finished = true;
    }
};

}} // namespace Slic3r::GUI
