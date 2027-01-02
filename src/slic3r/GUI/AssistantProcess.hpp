#pragma once
// Runs one command line tool for the assistant: without a shell, with only the environment, the folder
// and the files it is given. Stopping it takes its whole process tree along. All texts are UTF-8.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/prctl.h>
#include <sys/syscall.h>
#endif
#endif

namespace Slic3r { namespace GUI {

// Milliseconds since some moment, for measuring how long something takes.
inline std::uint64_t assistant_ticks()
{
    return std::uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

class AssistantProcess
{
public:
    struct Command
    {
        std::filesystem::path              exe;
        std::vector<std::string>           args;
        std::map<std::string, std::string> environment; // all of it: nothing else is passed on
        std::filesystem::path              folder, in, out, err; // no in: nothing to read
        std::string                        feed = {}; // instead of in: a short text, after which the input stays open until end_input()
    };

    AssistantProcess() = default;
    AssistantProcess(const AssistantProcess &) = delete;
    AssistantProcess &operator=(const AssistantProcess &) = delete;
    ~AssistantProcess() { stop(); }

    bool active() const { return bool(m_child); }

    static std::filesystem::path path(const std::string &text) { return std::filesystem::u8path(text); }
    static std::string           text(const std::filesystem::path &path) { return path.u8string(); }
    static void                  pause(unsigned milliseconds) { std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds)); }

#ifdef _WIN32
    static constexpr const char *suffix = ".exe";
    static constexpr char        path_separator = ';';

    static unsigned long id() { return GetCurrentProcessId(); }

    static std::string variable(const char *name)
    {
        const std::wstring key = widen(name);
        std::wstring       value(GetEnvironmentVariableW(key.c_str(), nullptr, 0), L'\0');
        if (!value.empty()) value.resize(GetEnvironmentVariableW(key.c_str(), &value[0], DWORD(value.size())));
        return narrow(value);
    }

    static bool same_name(const std::filesystem::path &a, const std::filesystem::path &b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; }
    static bool may_run(const std::filesystem::path &file)
    {
        std::error_code error;
        return std::filesystem::is_regular_file(file, error);
    }
    // The temporary folder of Windows belongs to the user already.
    static bool make_private_folder(const std::filesystem::path &folder)
    {
        std::error_code error;
        return std::filesystem::create_directory(folder, error);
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

    bool start(const Command &command)
    {
        stop();
        std::wstring line = quote(command.exe.wstring());
        for (const auto &arg : command.args) line += L" " + quote(widen(arg));

        SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
        const std::wstring  in = command.in.empty() ? L"NUL" : command.in.wstring();
        HANDLE              fed = INVALID_HANDLE_VALUE;
        if (!command.feed.empty()) {
            DWORD written = 0;
            // Room for all of it, so that writing does not wait for the tool.
            if (!CreatePipe(&fed, &m_feed, &inherit, DWORD(command.feed.size() + 1)))
                fed = INVALID_HANDLE_VALUE, m_feed = nullptr;
            else if (SetHandleInformation(m_feed, HANDLE_FLAG_INHERIT, 0)) // our end stays with us
                WriteFile(m_feed, command.feed.data(), DWORD(command.feed.size()), &written, nullptr);
        }
        // Only these three handles are inherited, never unrelated handles owned by the slicer.
        HANDLE handles[] = {!command.feed.empty() ? fed : CreateFileW(in.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr),
                            CreateFileW(command.out.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, 0, nullptr),
                            CreateFileW(command.err.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, 0, nullptr)};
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
            std::wstring environment = block(command.environment);
            ok = UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof(handles), nullptr, nullptr) &&
                 UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &m_job, sizeof(m_job), nullptr, nullptr) &&
                 CreateProcessW(command.exe.c_str(), &line[0], nullptr, nullptr, TRUE,
                                CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT, &environment[0], command.folder.c_str(),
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

    // Whether it has ended by itself, and how.
    bool ended(int &code)
    {
        if (!m_child || WaitForSingleObject(m_child, 0) == WAIT_TIMEOUT) return false;
        DWORD result = 1;
        GetExitCodeProcess(m_child, &result);
        code = int(result);
        stop();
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
        end_input();
    }

    // Tells a tool that was started with a feed that nothing more will come.
    void end_input()
    {
        if (m_feed) CloseHandle(m_feed);
        m_feed = nullptr;
    }

private:
    HANDLE m_child = nullptr, m_job = nullptr, m_feed = nullptr;

    static std::wstring widen(const std::string &utf8)
    {
        std::wstring wide(MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), &wide[0], int(wide.size()));
        return wide;
    }
    static std::string narrow(const std::wstring &wide)
    {
        std::string utf8(WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), nullptr, 0, nullptr, nullptr), '\0');
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), &utf8[0], int(utf8.size()), nullptr, nullptr);
        return utf8;
    }
    // Windows wants the names in alphabetical order, without looking at capitals.
    static std::wstring block(const std::map<std::string, std::string> &environment)
    {
        struct Less { bool operator()(const std::wstring &a, const std::wstring &b) const { return _wcsicmp(a.c_str(), b.c_str()) < 0; } };
        std::map<std::wstring, std::wstring, Less> sorted;
        for (const auto &[key, value] : environment) sorted[widen(key)] = widen(value);
        std::wstring text;
        for (const auto &[key, value] : sorted) (text += key + L"=" + value) += L'\0';
        return text += L'\0';
    }
#else
    static constexpr const char *suffix = "";
    static constexpr char        path_separator = ':';

    static unsigned long id() { return (unsigned long)(getpid()); }

    static std::string variable(const char *name)
    {
        const char *value = std::getenv(name);
        return value ? value : "";
    }

    static bool same_name(const std::filesystem::path &a, const std::filesystem::path &b) { return a == b; }
    // Whether no process with this number runs any more. A process of another user still counts as running.
    static bool has_ended(unsigned long number)
    {
        return number > 1 && number <= 0x7fffffff && kill(pid_t(number), 0) != 0 && errno == ESRCH;
    }
    static bool may_run(const std::filesystem::path &file)
    {
        std::error_code error;
        return std::filesystem::is_regular_file(file, error) && access(file.c_str(), X_OK) == 0;
    }
    // The temporary folder is shared with other users, who may not read the question or the photo.
    static bool make_private_folder(const std::filesystem::path &folder) { return mkdir(folder.c_str(), 0700) == 0; }

    bool start(const Command &command)
    {
        stop();
        // Between fork() and execve() only a few functions are allowed, so prepare everything here.
        const std::string exe = command.exe.string(), folder = command.folder.string(), in = command.in.empty() ? "/dev/null" : command.in.string(),
                          out = command.out.string(), err = command.err.string();
        std::vector<std::string> words{exe}, values;
        words.insert(words.end(), command.args.begin(), command.args.end());
        for (const auto &[key, value] : command.environment) values.push_back(key + "=" + value);
        auto pointers = [](std::vector<std::string> &texts) {
            std::vector<char *> list;
            for (auto &text : texts) list.push_back(&text[0]);
            list.push_back(nullptr);
            return list;
        };
        const std::vector<char *> argv = pointers(words), envp = pointers(values);
        const long                most  = sysconf(_SC_OPEN_MAX);
        const int                 files = int(most > 0 && most < 65536 ? most : 65536);

        int report[2], fed = -1; // report tells why the tool did not start; closes by itself when it did
        if (!command.feed.empty()) {
            int ends[2];
            if (pipe(ends) != 0) return false;
            for (int end : ends) fcntl(end, F_SETFD, FD_CLOEXEC);
            fed    = ends[0];
            m_feed = ends[1];
            // Before the tool exists, so it cannot have closed its end yet. A pipe has room for much more than this.
            if (write(m_feed, command.feed.data(), command.feed.size()) != ssize_t(command.feed.size())) {
                close(fed);
                end_input();
                return false;
            }
        }
        if (pipe(report) != 0) {
            if (fed >= 0) close(fed);
            end_input();
            return false;
        }
        fcntl(report[0], F_SETFD, FD_CLOEXEC);
        fcntl(report[1], F_SETFD, FD_CLOEXEC);
#ifdef __linux__
        const pid_t parent = getpid();
#endif
        sigset_t    all, before;
        sigfillset(&all);
        pthread_sigmask(SIG_SETMASK, &all, &before); // no handler of the slicer may run in the child
        const pid_t child = fork();
        if (child == 0) {
            setpgid(0, 0); // a group of its own, to stop everything it starts
#ifdef __linux__
            prctl(PR_SET_PDEATHSIG, SIGKILL); // also when the slicer crashes; macOS has nothing like it
            if (getppid() != parent) _exit(127);
#endif
            struct sigaction usual = {};
            usual.sa_handler       = SIG_DFL;
            for (int number = 1; number < NSIG; ++number) sigaction(number, &usual, nullptr);
            sigset_t none;
            sigemptyset(&none);
            sigprocmask(SIG_SETMASK, &none, nullptr);

            // Above the first three, which can be closed when the slicer has no terminal.
            const int channel = fcntl(report[1], F_DUPFD_CLOEXEC, 3);
            const int streams[] = {fcntl(fed >= 0 ? fed : open(in.c_str(), O_RDONLY), F_DUPFD_CLOEXEC, 3),
                                   fcntl(open(out.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600), F_DUPFD_CLOEXEC, 3),
                                   fcntl(open(err.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600), F_DUPFD_CLOEXEC, 3)};
            bool ok = true;
            for (int i = 0; i < 3; ++i) ok = ok && streams[i] >= 0 && dup2(streams[i], i) == i;
            if (ok && chdir(folder.c_str()) == 0) {
                // Nothing else that the slicer has open goes along.
                bool closed = false;
#if defined(__linux__) && defined(SYS_close_range)
                closed = syscall(SYS_close_range, 3u, ~0u, 4u /* CLOSE_RANGE_CLOEXEC */) == 0;
#endif
                for (int file = 3; !closed && file < files; ++file) fcntl(file, F_SETFD, FD_CLOEXEC);
                execve(exe.c_str(), argv.data(), envp.data());
            }
            const int     problem = errno;
            const ssize_t told    = write(channel, &problem, sizeof(problem));
            _exit(told == ssize_t(sizeof(problem)) ? 127 : 126);
        }
        pthread_sigmask(SIG_SETMASK, &before, nullptr);
        close(report[1]);
        if (fed >= 0) close(fed);
        if (child < 0) {
            close(report[0]);
            end_input();
            return false;
        }
        setpgid(child, child); // whoever is first
        int     problem = 0;
        ssize_t count;
        do count = read(report[0], &problem, sizeof(problem));
        while (count < 0 && errno == EINTR);
        close(report[0]);
        m_child = child;
        if (count != 0) {
            stop();
            return false;
        }
        return true;
    }

    // Whether it has ended by itself, and how.
    bool ended(int &code)
    {
        if (!m_child) return false;
        int status = 0;
#ifdef __APPLE__
        const pid_t done = waitpid(m_child, &status, WNOHANG); // waitid() is not reliable there
        if (done == 0 || (done < 0 && errno == EINTR)) return false;
        kill(-m_child, SIGKILL); // what it left running
#else
        siginfo_t info = {};
        if (waitid(P_PID, id_t(m_child), &info, WEXITED | WNOHANG | WNOWAIT) == 0 && info.si_pid == 0) return false;
        // Its number stays taken until it is waited for, so this cannot hit another process.
        kill(-m_child, SIGKILL);
        pid_t done;
        do done = waitpid(m_child, &status, 0);
        while (done < 0 && errno == EINTR);
#endif
        code    = done != m_child ? 1 : WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        m_child = 0;
        end_input();
        return true;
    }

    // Tells a tool that was started with a feed that nothing more will come.
    void end_input()
    {
        if (m_feed >= 0) close(m_feed);
        m_feed = -1;
    }

    void stop()
    {
        end_input();
        if (!m_child) return;
        kill(-m_child, SIGKILL);
        kill(m_child, SIGKILL);
        for (int i = 0; i < 200 && waitpid(m_child, nullptr, WNOHANG) == 0; ++i) pause(5);
        m_child = 0;
    }

private:
    pid_t m_child = 0;
    int   m_feed  = -1;
#endif
};

}} // namespace Slic3r::GUI
