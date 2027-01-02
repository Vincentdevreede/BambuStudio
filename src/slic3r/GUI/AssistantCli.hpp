#pragma once
// Runs an AI command line tool as an assistant provider.
//
// Every request gets its own temporary directory and a filtered environment. The request travels
// through stdin, never through a shell or the command line.
#include "AssistantProcess.hpp"
#include "AssistantProvider.hpp"
#include <atomic>
#include <chrono>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <regex>
#include <sstream>

namespace Slic3r { namespace GUI {

class CliAssistantProvider : public AssistantProvider
{
public:
    // configured_path is an optional absolute path that takes precedence over the known locations.
    explicit CliAssistantProvider(std::string configured_path) : m_configured(std::move(configured_path)) {}
    ~CliAssistantProvider() override { cancel(); }

    void set_timeout(std::uint64_t milliseconds) { m_timeout = milliseconds; }

    void start(const std::string &instructions, const std::string &data, const AssistantOptions &options, const std::string &photo = {}) override
    {
        for (const auto &option : {options.model, options.effort})
            if (!option.empty() && !is_assistant_option(option)) return finish(AssistantReply::failure(assistant_text("Invalid model choice.")));
        m_instructions = instructions;
        m_options      = options;
        m_photo        = photo;
        // Thinking harder takes longer.
        const std::uint64_t factor = options.effort == "xhigh" || options.effort == "max" ? 4 : options.effort == "high" ? 2 : 1;
        begin(Mode::Ask, m_timeout * factor, request(instructions, data));
    }

    void probe() override { begin(Mode::Probe, std::min<std::uint64_t>(m_timeout, 20000), {}); }

    void measure() override
    {
        m_limits.clear();
        begin(Mode::Measure, std::min<std::uint64_t>(m_timeout, 20000), {});
    }
    std::vector<AssistantLimit> limits() const override { return m_limits; }

    State poll() override
    {
        if (m_finished) return State::Finished;
        if (!m_process.active()) return State::Idle;
        Output result;
        if (!m_process.ended(result.code)) {
            // A tool that waits for more input ends by itself once it has answered and hears that nothing more comes.
            if (m_mode == Mode::Measure && m_limits.empty() && !(m_limits = read_limits(read(m_workspace / "stdout.txt"))).empty()) m_process.end_input();
            if (assistant_ticks() - m_started > m_limit)
                finish(AssistantReply::failure(assistant_text("Time-out: no answer received from %s.", {name()})));
            return m_finished ? State::Finished : State::Running;
        }
        result.out = read(m_workspace / "stdout.txt");
        result.err = read(m_workspace / "stderr.txt");
        if (m_mode == Mode::Measure) {
            m_limits = read_limits(result.out);
            finish({});
        } else if (asking())
            finish(answer(result));
        else if (auto failure = check(m_step++, result); !failure.error.empty())
            finish(failure);
        else if (m_mode == Mode::Probe && m_step == probe_checks())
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
        m_process.stop();
        remove_workspace();
        m_finished = false;
        m_reply    = {};
    }

    static constexpr const char *workspace_prefix = "bambu-assistant-";

    // Exactly the names make_workspace() creates: prefix, process id, tick count, counter.
    static bool is_workspace_name(const std::string &name)
    {
        static const std::regex pattern(std::string(workspace_prefix) + "[0-9]+-[0-9]+-[0-9]+");
        return std::regex_match(name, pattern);
    }

    // One of our folders that nobody uses any more: a day old, or on Linux, left by a process that no longer runs.
    static bool is_leftover(const std::string &name, bool day_old)
    {
        if (!is_workspace_name(name)) return false;
        if (day_old) return true;
#ifdef _WIN32
        return false;
#else
        const unsigned long owner = std::strtoul(name.c_str() + std::char_traits<char>::length(workspace_prefix), nullptr, 10);
        return owner != AssistantProcess::id() && AssistantProcess::has_ended(owner);
#endif
    }

#ifndef _WIN32
    // The program folders of the system, such as /usr/local/bin, /usr/bin and /bin. They are not written out here: the
    // AppImage build replaces every "/usr" in the program with "././". The C library names them, and keeps its own text.
    static std::vector<std::string> system_folders()
    {
        std::string named(confstr(_CS_PATH, nullptr, 0), '\0');
        if (named.empty() || confstr(_CS_PATH, &named[0], named.size()) == 0) return {"/bin"};
        named.pop_back(); // the closing zero
        std::vector<std::string> local, shared, base;
        std::istringstream       folders(named);
        for (std::string folder; std::getline(folders, folder, ':');) {
            const std::filesystem::path path(folder);
            if (folder.empty() || !path.is_absolute()) continue;
            if (path.parent_path() == path.root_path()) { base.push_back(folder); continue; } // /bin
            if (path.filename() == "bin") local.push_back(AssistantProcess::text(path.parent_path() / "local" / "bin"));
            shared.push_back(folder);
        }
        for (const auto &list : {shared, base}) local.insert(local.end(), list.begin(), list.end());
        return local;
    }
#endif

protected:
    struct Output { int code = 1; std::string out, err; };
    using Args = std::vector<std::string>;

    virtual std::string    executable() const   = 0; // name of the program, for example claude
    virtual Args           locations() const    = 0; // absolute paths where it can be, next to PATH
    virtual Args           environment_keys() const = 0; // extra variables this tool needs
    virtual std::map<std::string, std::string> environment_values() const { return {}; } // and what some always are
    virtual std::string    install_hint() const = 0;
    // Short calls that must succeed before the request itself is sent, such as a login check.
    virtual size_t         checks() const = 0;
    virtual size_t         probe_checks() const { return checks(); } // may add calls that only a probe needs
    virtual Args           check_args(size_t index) const = 0;
    virtual AssistantReply check(size_t index, const Output &result) = 0; // no error means success
    virtual Args           ask_args() const = 0;
    virtual AssistantReply answer(const Output &result) const = 0;
    virtual std::string    request(const std::string &instructions, const std::string &data) const = 0;
    virtual Args           measure_args() const = 0;
    virtual std::string    measure_feed() const { return {}; } // see AssistantProcess::Command
    // Gets what the tool has written so far, so there can be half a line at the end.
    virtual std::vector<AssistantLimit> read_limits(const std::string &out) const = 0;

    std::string        file(const char *leaf) const { return AssistantProcess::text(m_workspace / leaf); }
    const std::string &instructions() const { return m_instructions; } // also as instructions.txt in the workspace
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

    static std::string read(const std::filesystem::path &path)
    {
        constexpr uintmax_t limit = 8 << 20; // the model catalog of Codex is close to 1 MB
        std::error_code error;
        const uintmax_t size = std::filesystem::file_size(path, error);
        if (error) return {};
        std::ifstream stream(path, std::ios::binary);
        std::string   text(size_t(std::min(size, limit)), '\0');
        stream.read(&text[0], std::streamsize(text.size()));
        text.resize(size_t(stream.gcount()));
        return text;
    }

#ifndef _WIN32
    // A program started from the desktop does not always get the PATH of a terminal.
    static Args usual_places(const std::string &tool)
    {
        const std::string home = AssistantProcess::variable("HOME");
        Args              folders = {home + "/.local/bin", home + "/.npm-global/bin", home + "/.volta/bin", home + "/.bun/bin"}, paths;
        for (const auto &folder : system_folders()) folders.push_back(folder);
        for (const char *folder : {"/home/linuxbrew/.linuxbrew/bin", "/opt/homebrew/bin"}) folders.push_back(folder);
        for (const auto &folder : folders) paths.push_back(folder + "/" + tool);
        // nvm keeps the tools of npm with every version of Node.js; the newest file first.
        std::vector<std::pair<std::filesystem::file_time_type, std::string>> versions;
        std::error_code error;
        for (std::filesystem::directory_iterator it(home + "/.nvm/versions/node", error), end; !error && it != end; it.increment(error)) {
            std::error_code missing;
            const auto      exe  = it->path() / "bin" / tool;
            const auto      time = std::filesystem::last_write_time(exe, missing);
            if (!missing) versions.emplace_back(time, exe.string());
        }
        std::sort(versions.rbegin(), versions.rend());
        for (const auto &version : versions) paths.push_back(version.second);
        return paths;
    }
#endif

    static nlohmann::json parse(const std::string &text) { return nlohmann::json::parse(text, nullptr, false); }

    // The first line with a message that fits.
    template<class Fits> static nlohmann::json find_line(const std::string &out, Fits fits)
    {
        std::istringstream lines(out);
        for (std::string line; std::getline(lines, line);)
            if (auto message = parse(line); message.is_object() && fits(message)) return message;
        return {};
    }
    // What is there below these keys, or null.
    static nlohmann::json inside(const nlohmann::json &message, std::initializer_list<const char *> keys)
    {
        const nlohmann::json *found = &message;
        for (const char *key : keys) {
            if (!found->is_object() || !found->contains(key)) return {};
            found = &(*found)[key];
        }
        return *found;
    }
    static void add_limit(std::vector<AssistantLimit> &limits, AssistantLimit limit)
    {
        if (limit.minutes <= 0 || !std::isfinite(limit.used) || limit.model.size() > 40 || limits.size() >= 6) return;
        limit.used = std::clamp(limit.used, 0., 100.);
        limits.push_back(std::move(limit));
    }
    // Such as 2026-12-30T22:50:00+00:00, with or without a fraction. Another time zone than UTC is not expected: 0.
    static std::int64_t utc_seconds(const std::string &text)
    {
        std::tm            time = {};
        std::istringstream stream(text);
        std::string        rest;
        stream >> std::get_time(&time, "%Y-%m-%dT%H:%M:%S");
        if (!stream) return 0;
        std::getline(stream, rest);
        if (!rest.empty() && rest[0] == '.') rest.erase(0, std::min(rest.find_first_not_of("0123456789", 1), rest.size()));
        if (rest != "Z" && rest != "+00:00") return 0;
#ifdef _WIN32
        return std::max<std::int64_t>(0, _mkgmtime(&time));
#else
        return std::max<std::int64_t>(0, timegm(&time));
#endif
    }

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
    enum class Mode { Ask, Probe, Measure };

    std::filesystem::path m_workspace, m_exe;
    std::string           m_configured, m_instructions, m_photo;
    AssistantProcess      m_process;
    size_t                m_step = 0;
    std::uint64_t         m_started = 0, m_timeout = 180000, m_limit = 0;
    bool                  m_finished = false;
    Mode                  m_mode = Mode::Ask;
    std::vector<AssistantLimit> m_limits;
    AssistantReply        m_reply;
    AssistantOptions      m_options;

    bool asking() const { return m_mode == Mode::Ask && m_step == checks(); }

    AssistantReply launch_failure() const
    {
        return AssistantReply::failure(assistant_text("Cannot start the %s CLI. %s", {name(), install_hint()}), AssistantProblem::NotInstalled);
    }

    void begin(Mode mode, std::uint64_t limit, const std::string &input)
    {
        cancel();
        m_mode    = mode;
        m_limit   = limit;
        m_step    = 0;
        m_started = assistant_ticks();
        m_exe     = locate();
        if (m_exe.empty())
            finish(AssistantReply::failure(assistant_text("%s CLI not found. %s", {name(), install_hint()}), AssistantProblem::NotInstalled));
        else if (!make_workspace() || !write(m_workspace / "request.txt", input) || !write(m_workspace / "schema.json", contract) ||
                 (mode == Mode::Ask && !write(m_workspace / "instructions.txt", m_instructions)) ||
                 (mode == Mode::Ask && !m_photo.empty() && !write(m_workspace / "photo.jpg", m_photo)))
            finish(AssistantReply::failure(assistant_text("Cannot write temporary files.")));
        else if (!launch())
            finish(launch_failure());
    }

    // Only an absolute path to the expected program is ever started: no .cmd shims, no relative PATH entries.
    std::filesystem::path locate() const
    {
        const std::string expected = executable() + AssistantProcess::suffix, path = AssistantProcess::variable("PATH");
        Args              candidates{m_configured}, found = locations();
        std::istringstream folders(path);
        for (std::string folder; std::getline(folders, folder, AssistantProcess::path_separator);)
            if (!folder.empty()) found.push_back(AssistantProcess::text(AssistantProcess::path(folder) / expected));
#ifndef _WIN32
        // What the user has in PATH says more than a list of usual places.
        std::rotate(found.begin(), found.begin() + std::ptrdiff_t(locations().size()), found.end());
#endif
        candidates.insert(candidates.end(), found.begin(), found.end());
        for (const auto &candidate : candidates) {
            if (candidate.rfind("\\\\", 0) == 0) continue; // an unreachable network share would block the GUI
            const auto exe = AssistantProcess::path(candidate);
            if (exe.is_absolute() && AssistantProcess::same_name(exe.filename(), expected) && AssistantProcess::may_run(exe)) return exe;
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
            // Most of these are of other programs, and their names do not have to be valid Unicode.
            static const auto prefix = fs::path(workspace_prefix).native();
            if (it->path().filename().native().compare(0, prefix.size(), prefix) != 0) continue;
            const std::string name = AssistantProcess::text(it->path().filename());
            if (!is_workspace_name(name) || !it->is_directory(ignored)) continue;
            const bool day_old = it->last_write_time(ignored) < old && !ignored;
            if (is_leftover(name, day_old)) fs::remove_all(it->path(), ignored);
        }
        swept = true;
        static std::atomic<unsigned> counter{0};
        for (int attempt = 0; attempt < 10; ++attempt) {
            m_workspace = temp / (workspace_prefix + std::to_string(AssistantProcess::id()) + "-" + std::to_string(assistant_ticks()) + "-" + std::to_string(counter++));
            if (AssistantProcess::make_private_folder(m_workspace)) return true;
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
            AssistantProcess::pause(10);
        }
        m_workspace.clear();
    }

    static bool write(const std::filesystem::path &path, const std::string &bytes)
    {
        std::ofstream stream(path, std::ios::binary);
        stream.write(bytes.data(), std::streamsize(bytes.size()));
        stream.close();
        return !stream.fail();
    }

    // An allow list: API keys and tokens of other programs never reach the tool, which also keeps
    // it from silently switching from the subscription to pay-per-use API billing.
    std::map<std::string, std::string> environment() const
    {
#ifdef _WIN32
        Args keys{"SystemRoot", "SystemDrive", "windir", "ComSpec", "OS", "PROCESSOR_ARCHITECTURE", "NUMBER_OF_PROCESSORS",
                  "USERPROFILE", "HOMEDRIVE", "HOMEPATH", "USERNAME", "USERDOMAIN", "APPDATA", "LOCALAPPDATA", "ProgramData",
                  "ProgramFiles", "ProgramFiles(x86)", "ProgramW6432", "TEMP", "TMP",
                  "HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY", "NO_PROXY", "NODE_EXTRA_CA_CERTS", "SSL_CERT_FILE"};
#else
        // Not LD_LIBRARY_PATH: an AppImage points that to its own libraries. The session bus gives access to the key ring.
        Args keys{"HOME", "USER", "LOGNAME", "SHELL", "LANG", "LC_ALL", "LC_CTYPE", "TZ", "TMPDIR",
                  "XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME", "XDG_RUNTIME_DIR", "DBUS_SESSION_BUS_ADDRESS",
                  "HTTP_PROXY", "HTTPS_PROXY", "ALL_PROXY", "NO_PROXY", "http_proxy", "https_proxy", "all_proxy", "no_proxy",
                  "NODE_EXTRA_CA_CERTS", "SSL_CERT_FILE", "SSL_CERT_DIR"};
#endif
        for (auto &key : environment_keys()) keys.push_back(key);
        std::map<std::string, std::string> values = environment_values();
        for (const auto &key : keys)
            if (auto value = AssistantProcess::variable(key.c_str()); !value.empty()) values[key] = value;
#ifdef _WIN32
        const std::string root = values["SystemRoot"];
        values["PATH"] = root + "\\System32;" + root;
#else
        // A tool from npm is a script for the Node.js next to it.
        values["PATH"] = m_exe.parent_path().string();
        for (const auto &folder : system_folders()) values["PATH"] += ":" + folder;
#endif
        return values;
    }

    bool launch()
    {
        const bool                measuring = m_mode == Mode::Measure;
        AssistantProcess::Command command{m_exe, measuring ? measure_args() : asking() ? ask_args() : check_args(m_step), environment(), m_workspace, {}, m_workspace / "stdout.txt", m_workspace / "stderr.txt"};
        if (asking()) command.in = m_workspace / "request.txt";
        if (measuring) command.feed = measure_feed();
        return m_process.start(command);
    }

    void finish(AssistantReply reply)
    {
        cancel();
        m_reply    = std::move(reply);
        m_finished = true;
    }
};

}} // namespace Slic3r::GUI
