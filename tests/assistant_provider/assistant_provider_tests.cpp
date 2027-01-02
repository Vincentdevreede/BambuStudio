#define CATCH_CONFIG_RUNNER
#include <catch2/catch.hpp>
#include "slic3r/GUI/AssistantHistory.hpp"
#include "slic3r/GUI/AssistantProviders.hpp"
#include "slic3r/GUI/AssistantSaved.hpp"
#include "slic3r/GUI/AssistantLog.hpp"
#include "slic3r/GUI/AssistantInfo.hpp"
#include <iostream>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

using namespace Slic3r::GUI;
using Json = nlohmann::json;
namespace fs = std::filesystem;

// ---------------------------------------------------------------------------------------------
// Fake command line tool: a copy of this program named claude or codex. It behaves as
// described in scenario.json next to it and records every call in calls.json.
// ---------------------------------------------------------------------------------------------
#ifdef _WIN32
static char **environment_list() { return std::getenv("PATH") ? _environ : _environ; } // filled at the first use
static void   set_variable(const std::string &name, const std::string &value) { _putenv_s(name.c_str(), value.c_str()); }
#else
extern char **environ;
static char **environment_list() { return environ; }
static void   set_variable(const std::string &name, const std::string &value) { value.empty() ? unsetenv(name.c_str()) : setenv(name.c_str(), value.c_str(), 1); }
#endif

static Json load(const fs::path &path)
{
    std::ifstream stream(path);
    return Json::parse(stream, nullptr, false);
}

static void store(const fs::path &path, const Json &json) { std::ofstream(path) << json.dump(); }

// A process of a process, which has to stop along with the tool.
static unsigned long start_long_child()
{
#ifdef _WIN32
    STARTUPINFOW        startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    std::wstring        command = L"ping.exe -n 60 127.0.0.1";
    CreateProcessW(nullptr, &command[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
    return process.dwProcessId;
#else
    const pid_t child = fork();
    if (child == 0) {
        execl("/bin/sleep", "sleep", "60", (char *) nullptr);
        _exit(127);
    }
    return (unsigned long)(child);
#endif
}

static int fake_cli(const fs::path &self, const std::vector<std::string> &args)
{
    const fs::path folder   = self.parent_path();
    const Json     scenario = load(folder / "scenario.json");
    Json           call     = {{"args", args}, {"env", Json::array()}, {"cwd", AssistantProcess::text(fs::current_path())}, {"files", 0}};
    for (char **entry = environment_list(); *entry; ++entry) {
        const std::string text(*entry);
        if (text[0] != '=') call["env"].push_back(text.substr(0, text.find('=')));
    }
    call["path"] = AssistantProcess::variable("PATH");
#ifndef _WIN32
    for (int file = 3; file < 256; ++file)
        if (fcntl(file, F_GETFD) != -1) call["files"] = call["files"].get<int>() + 1;
#endif
    for (size_t i = 0; i + 1 < args.size(); ++i)
        if (args[i] == "--system-prompt-file") {
            std::ifstream file(AssistantProcess::path(args[i + 1]), std::ios::binary);
            call["instructions"] = std::string(std::istreambuf_iterator<char>(file), {});
        }
    const std::string first = args.empty() ? "" : args[0];
    const std::string step  = first == "auth" || first == "login" ? "login" : first == "features" ? "features" : first == "debug" ? "models" : first == "app-server" || (args.size() > 1 && args[1] == "/usage") ? "usage" : "ask";
    if (step == "ask") call["stdin"] = std::string(std::istreambuf_iterator<char>(std::cin), {});
    // The app server reads its requests while its input stays open, and answers the last one.
    if (first == "app-server")
        for (std::string line; call["feed"].size() < 3 && std::getline(std::cin, line);) call["feed"].push_back(Json::parse(line));
    Json calls = load(folder / "calls.json");
    if (!calls.is_array()) calls = Json::array();
    calls.push_back(call);
    store(folder / "calls.json", calls);

    const Json act = scenario.value(step, Json::object());
    if (act.value("spawn_child", false)) {
        store(folder / "child.json", start_long_child());
    }
    AssistantProcess::pause(act.value("sleep", 0));
    std::cout << act.value("out", "");
    std::cerr << act.value("err", "");
    for (size_t i = 0; i + 1 < args.size(); ++i)
        if (args[i] == "-o" && act.contains("reply")) std::ofstream(AssistantProcess::path(args[i + 1])) << act["reply"].get<std::string>();
    if (first == "app-server") {
        std::cout.flush();
        std::cin.get(); // until its input ends
        store(folder / "ended.json", bool(std::cin.eof()));
    }
    return act.value("code", 0);
}

// ---------------------------------------------------------------------------------------------
static fs::path self_path()
{
#ifdef _WIN32
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    return path;
#elif defined(__APPLE__)
    char     path[4096];
    uint32_t size = sizeof(path);
    return _NSGetExecutablePath(path, &size) == 0 ? fs::canonical(path) : fs::path();
#else
    return fs::read_symlink("/proc/self/exe");
#endif
}

static size_t workspaces()
{
    const std::string prefix = "bambu-assistant-" + std::to_string(AssistantProcess::id()) + "-";
    size_t            count  = 0;
    for (const auto &entry : fs::directory_iterator(fs::temp_directory_path()))
        if (AssistantProcess::text(entry.path().filename()).rfind(prefix, 0) == 0) ++count;
    return count;
}

struct FakeTool
{
    fs::path folder, exe;
    FakeTool(const std::string &name, const Json &scenario)
    {
        static int number = 0;
        folder = fs::temp_directory_path() / ("assistant tests " + std::to_string(AssistantProcess::id()) + "-" + std::to_string(number++));
        exe    = folder / (name + AssistantProcess::suffix);
        fs::create_directories(folder);
        fs::copy_file(self_path(), exe);
        store(folder / "scenario.json", scenario);
    }
    ~FakeTool()
    {
        std::error_code ignored;
        fs::remove_all(folder, ignored);
    }
    Json calls() const { return load(folder / "calls.json"); }
};

static AssistantReply wait(AssistantProvider &provider)
{
    const std::uint64_t begin = assistant_ticks();
    while (provider.poll() == AssistantProvider::State::Running && assistant_ticks() - begin < 20000) AssistantProcess::pause(5);
    REQUIRE(provider.poll() == AssistantProvider::State::Finished);
    return provider.take();
}

template<class Provider> static AssistantReply ask(const FakeTool &tool, const std::string &data = "{}", const AssistantOptions &options = {})
{
    Provider provider(AssistantProcess::text(tool.exe));
    provider.start("Instructies", data, options);
    AssistantReply reply = wait(provider);
    CHECK(provider.poll() == AssistantProvider::State::Idle);
    CHECK(workspaces() == 0);
    return reply;
}

static const std::string good_reply = R"({"answer":"Prima","direct":true,"actions":[{"type":"remove","objects":[0],"parts":[2,1],"setting":"","value":"","x":0,"y":0,"z":0,"variant":0}]})";
static const Json        good_content = Json::parse(R"({"answer":"Prima","direct":true,"actions":[{"type":"remove","objects":[0],"parts":[1,2],"setting":"","value":"","x":0.0,"y":0.0,"z":0.0,"variant":0}],"next":""})");
static const Json        claude_login = {{"out", R"({"loggedIn":true,"authMethod":"claude.ai","apiProvider":"firstParty"})"}};
static const Json        codex_login  = {{"err", "Logged in using ChatGPT\n"}};
static const Json        codex_features = {{"out", "apps                 stable             true\nshell_tool           stable             true\nnew_thing            stable             true\n"}};

static Json claude(const Json &ask) { return {{"login", claude_login}, {"ask", ask}}; }
static Json codex(const Json &ask) { return {{"login", codex_login}, {"features", codex_features}, {"ask", ask}}; }
static Json claude_ok() { return claude({{"out", R"({"type":"result","subtype":"success","is_error":false,"structured_output":)" + good_reply + "}"}}); }

static bool contains(const Json &list, const std::string &value) { return std::find(list.begin(), list.end(), value) != list.end(); }

TEST_CASE("Texts of the Project tab become HTML and come back", "[info]")
{
    using namespace AssistantInfo;
    const std::string text = "A **sturdy** stand.\nFits < 9 mm & more.\n\n## Print\n- 0.2 mm layers\n- No support\n\nHave fun!";
    const std::string html = to_html(text);
    CHECK(html == "<p>A <strong>sturdy</strong> stand.<br>Fits &lt; 9 mm &amp; more.</p><h4>Print</h4><ul><li>0.2 mm layers</li><li>No support</li></ul><p>Have fun!</p>");
    CHECK(to_text(html) == text);
    CHECK(to_html("").empty());
    CHECK(to_html("2 ** 3") == "<p>2 ** 3</p>");
    CHECK(to_html("#1 in size") == "<p>#1 in size</p>");
    // A provider cannot bring in markup.
    CHECK(to_html("<img src=x onerror=alert(1)>") == "<p>&lt;img src=x onerror=alert(1)&gt;</p>");
    CHECK(to_text(to_html("<b>&lt;")) == "<b>&lt;");
}

TEST_CASE("Descriptions made elsewhere can be read", "[info]")
{
    using namespace AssistantInfo;
    CHECK(to_text("<div class=\"a\"><p>One&nbsp;two</p>\n<p>caf&#233; &#x20AC;5</p></div>") == "One two\n\ncaf\xC3\xA9 \xE2\x82\xAC" "5");
    CHECK(to_text("<ul><li><p>First</p></li><li><p>Second</p></li></ul>") == "- First\n- Second");
    CHECK(to_text("a<script>bad()</script>b<style>p{}</style>c") == "abc");
    CHECK(to_text("text <unfinished") == "text");
    CHECK(to_text("5 &unknown; & 6 &#0;") == "5 &unknown; & 6");
    CHECK(has_picture("<p><IMG src='a'></p>"));
    CHECK(!has_picture("<p>img</p>"));
    CHECK(has_link("<p>See <A href='https://example.com'>the manual</A></p>"));
    CHECK(has_link("<iframe src='a'></iframe>"));
    CHECK(!has_link("<abbr>a</abbr><article>a href</article><p>a</p>")); // other names that start the same
    CHECK(has_link("text <a"));
    CHECK(to_text("<p>x<img src=\"data:image/png;base64,AAAA\"></p>") == "x[picture]");
}

TEST_CASE("Only complete numbers are read", "[assistant]")
{
    double value   = 0;
    bool   percent = false;
    CHECK((parse_assistant_number("0.2", value, percent) && value == Approx(0.2) && !percent));
    CHECK((parse_assistant_number(" 0,28 ", value, percent) && value == Approx(0.28)));
    CHECK((parse_assistant_number("15 %", value, percent) && value == Approx(15) && percent));
    CHECK((parse_assistant_number("-5", value, percent) && value == Approx(-5)));
    for (const char *bad : {"", " ", "%", "4abc", "0.2 mm", "1,2,3", "nan", "inf", "0x10", "1e5", "--1"}) {
        INFO(bad);
        CHECK_FALSE(parse_assistant_number(bad, value, percent));
    }
}

TEST_CASE("Conversations are kept and opened again", "[assistant]")
{
    const fs::path folder = fs::temp_directory_path() / ("assistant-history-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const AssistantHistory history(folder);
    auto chat = [](const std::string &title) {
        return Json{{"title", title}, {"project", "Bloem \xC3\xA9"}, {"time", 1798000000}, {"messages", {{{"kind", "user"}, {"text", title}, {"photo", 0}}, {{"kind", "answer"}, {"text", "Ja"}, {"by", "Codex"}}}},
                    {"conversation", {{{"from", "user"}, {"text", title}}}}};
    };
    CHECK(history.list().empty());
    const std::string id = history.new_id();
    REQUIRE(AssistantHistory::is_id(id));
    REQUIRE(history.save(id, chat("Lijn uit")));
    CHECK(history.load(id) == chat("Lijn uit"));
    CHECK(history.new_id() != id);
    REQUIRE(history.save(id, chat("Lijn alles uit"))); // the same conversation, further on
    REQUIRE(history.list().size() == 1);
    CHECK(history.list()[0] == Json({{"id", id}, {"title", "Lijn alles uit"}, {"project", "Bloem \xC3\xA9"}, {"time", 1798000000}}));

    // The last conversation about a project file, also after that file was moved.
    const fs::path first = folder / "first" / "Bloem.3mf", second = folder / "second" / "Bloem.3mf";
    fs::create_directories(first.parent_path());
    fs::create_directories(second.parent_path());
    { std::ofstream(first) << "x"; }
    { std::ofstream(second) << "x"; }
    auto about = [&](const std::string &title, const fs::path &file) { Json row = chat(title); row["file"] = file.u8string(); return row; };
    auto used  = [&](const std::string &name, int hours) { fs::last_write_time(folder / (name + ".json"), fs::file_time_type::clock::now() + std::chrono::hours(hours)); };
    REQUIRE(history.save("1100000000000", about("oud", first)));
    REQUIRE(history.save("1100000000001", about("nieuw", first)));
    used("1100000000000", -2);
    used("1100000000001", -1);
    CHECK(history.last_about(first.u8string()) == "1100000000001");
    used("1100000000000", 1); // went on with the older one
    CHECK(history.last_about(first.u8string()) == "1100000000000");
    CHECK(history.last_about(second.u8string()).empty()); // the other file with that name is still there
    fs::remove(first);
    CHECK(history.last_about(second.u8string()) == "1100000000000");
    CHECK(history.last_about((folder / "Anders.3mf").u8string()).empty());
    CHECK(history.last_about("").empty());
    // So that a window notices that another one wrote or deleted it.
    const auto kept = history.written("1100000000000");
    REQUIRE(kept);
    used("1100000000000", 3);
    CHECK(history.written("1100000000000") != kept);
    CHECK_FALSE(history.written("1199999999999"));
    CHECK_FALSE(history.written("../1100000000000"));
    REQUIRE(history.remove("1100000000000"));
    REQUIRE(history.remove("1100000000001"));

    // Only its own names, never another path.
    for (const char *bad : {"", "..", "../0000000000000", "1", "000000000000a", "C:\\00000000000"}) {
        INFO(bad);
        CHECK_FALSE(history.save(bad, chat("x")));
        CHECK(history.load(bad).is_null());
        CHECK_FALSE(history.remove(bad));
    }
    // Damaged files are left out of the list.
    { std::ofstream(folder / "1000000000000.json") << "{\"title\":"; }
    Json odd = chat("x");
    odd["messages"][0].erase("text");
    REQUIRE(history.save("1000000000001", odd));
    CHECK(history.load("1000000000000").is_null());
    CHECK(history.load("1000000000001").is_null());
    CHECK(history.list().size() == 1);

    // The oldest ones make room.
    for (int i = 0; i < int(AssistantHistory::most) + 5; ++i) REQUIRE(history.save(std::to_string(1900000000000 + i), chat(std::to_string(i))));
    CHECK(history.ids().size() == AssistantHistory::most);
    CHECK(history.list()[0]["title"] == std::to_string(AssistantHistory::most + 4));
    CHECK(history.load(id).is_null());
    const std::string oldest = history.ids().back(); // used again, so it is not the first to go
    fs::last_write_time(folder / (oldest + ".json"), fs::file_time_type::clock::now() + std::chrono::hours(1));
    CHECK(history.ids().front() == oldest);
    CHECK(history.remove(history.ids().front()));
    CHECK(history.ids().size() == AssistantHistory::most - 1);
    fs::remove_all(folder);
}

TEST_CASE("The file with saved instructions survives a round trip and refuses what it is not", "[assistant]")
{
    AssistantSaved::File file;
    REQUIRE(AssistantSaved::save(file.instructions, "PETG", "Use my standard for PETG") == AssistantSaved::Saved::Added);
    file.share_log  = false;
    const auto back = AssistantSaved::read_file(AssistantSaved::write_file(file));
    REQUIRE(back);
    CHECK(back->instructions == file.instructions);
    CHECK_FALSE(back->share_log);
    CHECK(AssistantSaved::read_file(R"({"instructions":[]})")->share_log);
    CHECK_FALSE(AssistantSaved::read_file(R"({"instructions":[],"share_print_log":"yes"})")->share_log); // only a real true
    CHECK(AssistantSaved::read_file(R"({"instructions":"x"})")->instructions.empty());
    for (const char *bad : {"", "[]", "null", "{}", "{\"instructions\":"}) CHECK_FALSE(AssistantSaved::read_file(bad));
}

TEST_CASE("Replies are normalized or refused", "[assistant]")
{
    // Saving and exporting are actions of their own, without anything else that a provider could add.
    for (const char *type : {"save", "export"}) {
        Json action = Json::parse(good_reply)["actions"][0];
        action["type"] = type;
        action["objects"] = Json::array();
        action["parts"]   = Json::array();
        action["value"]   = "stl";
        action["path"]    = "/home/someone/.ssh/id_rsa";
        const auto saved = normalize_assistant_reply({{"answer", "Done"}, {"direct", true}, {"actions", {action}}});
        REQUIRE(saved.error.empty());
        CHECK(saved.content["actions"][0]["type"] == type);
        CHECK_FALSE(saved.content["actions"][0].contains("path"));
    }
    Json raw     = Json::parse(good_reply);
    raw["extra"] = raw["actions"][0]["extra"] = 1;
    raw["actions"][0]["parts"] = {2, 1, 2};
    auto reply = normalize_assistant_reply(raw);
    CHECK(reply.error.empty());
    CHECK(reply.content == good_content);

    // Only a real true counts, and only together with an action.
    raw["direct"] = "true";
    CHECK(normalize_assistant_reply(raw).content["direct"] == false);
    for (const Json &next : {Json("Ik kijk of het oor vastzit."), Json(""), Json("  \n"), Json(5), Json(std::string(2001, 'x')), Json()}) { // what it wants to do after this
        raw["next"] = next;
        CHECK(normalize_assistant_reply(raw).content["next"] == (next == "Ik kijk of het oor vastzit." ? next : Json("")));
    }
    raw.erase("direct");
    CHECK(normalize_assistant_reply(raw).content["direct"] == false);
    CHECK(normalize_assistant_reply({{"answer", "x"}, {"direct", true}, {"actions", Json::array()}}).content["direct"] == false);
    { // one filament per colour of a logo, also on an object
        Json logo = {{"answer", "x"}, {"direct", true}, {"actions", Json::array({{{"type", "logo"}, {"objects", {0}}, {"parts", {3, 0, 1, 3}}, {"setting", "front"}, {"value", ""}, {"x", 40}, {"y", 0}, {"z", 0}, {"variant", 0}}})}};
        CHECK(normalize_assistant_reply(logo).content["actions"][0]["parts"] == Json({3, 0, 1, 3}));
    }
    for (const std::vector<int> &slots : std::vector<std::vector<int>>{{3, 2}, {2, 2}}) { // the letters and the plate of a name plate
        Json sign = {{"answer", "x"}, {"direct", true}, {"actions", Json::array({{{"type", "text"}, {"objects", Json::array()}, {"parts", slots}, {"setting", "sign"}, {"value", "Emma"}, {"x", 0}, {"y", 0}, {"z", 0}, {"variant", 0}}})}};
        CHECK(normalize_assistant_reply(sign).content["actions"][0]["parts"] == Json(slots));
        sign["actions"][0]["objects"] = {0}; // on an object there is only one
        CHECK(normalize_assistant_reply(sign).content["actions"][0]["parts"] == Json(std::set<int>(slots.begin(), slots.end())));
        sign["actions"][0]["type"] = "filament";
        CHECK(normalize_assistant_reply(sign).content["actions"][0]["parts"] == Json(std::set<int>(slots.begin(), slots.end())));
    }

    auto refused = [](const char *path, const Json &value) {
        Json changed = Json::parse(good_reply);
        changed[Json::json_pointer(path)] = value;
        INFO(changed.dump());
        CHECK_FALSE(normalize_assistant_reply(changed).error.empty());
    };
    refused("/answer", "");
    refused("/answer", 1);
    refused("/actions", nullptr);
    refused("/actions/0", 1);
    Json written = Json::parse(good_reply); // only a text of the Project tab can be long
    written["actions"][0]["value"] = std::string(5000, 'a');
    CHECK_FALSE(normalize_assistant_reply(written).error.empty());
    written["actions"][0]["type"] = "info";
    CHECK(normalize_assistant_reply(written).content["actions"][0]["value"].get<std::string>().size() == 5000);
    written["actions"][0]["value"] = std::string(40000, 'a');
    CHECK_FALSE(normalize_assistant_reply(written).error.empty());
    for (const char *type : {"align", "kind", "merge", "distribute", "printable", "repair", "simplify", "smooth", "units", "retext", "info"}) {
        Json known = Json::parse(good_reply);
        known["actions"][0]["type"] = type;
        CHECK(normalize_assistant_reply(known).content["actions"][0]["type"] == type);
        CHECK(std::string(AssistantProvider::contract).find("\"" + std::string(type) + "\"") != std::string::npos);
    }
    for (const char *type : {"align", "merge"}) { // the first one stays where it is
        Json ordered = Json::parse(good_reply);
        ordered["actions"][0]["type"]    = type;
        ordered["actions"][0]["objects"] = {3, 1, 3, 2};
        CHECK(normalize_assistant_reply(ordered).content["actions"][0]["objects"] == Json({3, 1, 2}));
        CHECK(normalize_assistant_reply(ordered).content["actions"][0]["parts"] == Json({2, 1}));
    }
    refused("/actions/0/type", "print");
    refused("/actions/0/type", 1);
    refused("/actions/0/objects", "0");
    refused("/actions/0/parts", {-1});
    refused("/actions/0/parts", {1.5});
    refused("/actions/0/parts", {"1"});
    refused("/actions/0/parts", {18446744073709551615ull});
    refused("/actions/0/x", "1");
    refused("/actions/0/x", 1e9);
    refused("/actions/0/value", 1);
    refused("/actions/0/variant", 5);
    refused("/actions/0/variant", -1);
    refused("/actions/0/variant", "1");
    refused("/actions/0/variant", 1.5);
    refused("/actions/0/value", std::string(200, 'x'));
    Json many = Json::parse(good_reply);
    for (int i = 0; i < 40; ++i) many["actions"].push_back(many["actions"][0]);
    CHECK_FALSE(normalize_assistant_reply(many).error.empty());
    for (const char *key : {"type", "objects", "parts", "setting", "value"}) {
        INFO(key);
        Json missing = Json::parse(good_reply);
        missing["actions"][0].erase(key);
        CHECK_FALSE(normalize_assistant_reply(missing).error.empty());
    }
    for (const char *bad : {"null", "[]", R"({"answer":"x"})"}) CHECK_FALSE(normalize_assistant_reply(Json::parse(bad)).error.empty());
}

TEST_CASE("Only our own crash leftovers qualify for cleanup", "[assistant]")
{
    CHECK(CliAssistantProvider::is_workspace_name("bambu-assistant-12-345-0"));
    for (auto name : {"bambu-assistant-backup", "bambu-assistant-12-345", "bambu-assistant-12-345-0-x", "mijn bambu-assistant-1-2-3"})
        CHECK_FALSE(CliAssistantProvider::is_workspace_name(name));
    CHECK(CliAssistantProvider::is_leftover("bambu-assistant-12-345-0", true));
    CHECK_FALSE(CliAssistantProvider::is_leftover("bambu-assistant-backup", true));
    const std::string own = "bambu-assistant-" + std::to_string(AssistantProcess::id()) + "-345-0";
    CHECK_FALSE(CliAssistantProvider::is_leftover(own, false));
#ifndef _WIN32
    // A crash leaves the folder behind; once its process is gone, it need not wait a day.
    const pid_t ended = fork();
    if (ended == 0) _exit(0);
    waitpid(ended, nullptr, 0);
    CHECK(CliAssistantProvider::is_leftover("bambu-assistant-" + std::to_string(ended) + "-345-0", false));
    CHECK_FALSE(CliAssistantProvider::is_leftover("bambu-assistant-1-345-0", false)); // runs, under another user
    CHECK_FALSE(CliAssistantProvider::is_leftover("bambu-assistant-99999999999-345-0", false));
#endif
}

TEST_CASE("Claude answers through the structured output", "[assistant]")
{
    FakeTool          tool("claude", claude_ok());
    const std::string data  = "{\"naam\":\"\\\" & del /q * | \xC3\xA9 %PATH%\"}";
    const auto        reply = ask<ClaudeCliProvider>(tool, data);
    CHECK(reply.error == "");
    CHECK(reply.content == good_content);

    const Json calls = tool.calls();
    REQUIRE(calls.size() == 2);
    CHECK(calls[0]["args"] == Json({"auth", "status"}));
    CHECK(calls[1]["stdin"] == data);
    const Json args = calls[1]["args"];
    // Quoting survives: the schema and the empty tool list arrive as single arguments.
    CHECK(contains(args, AssistantProvider::short_contract()));
    const auto tools = std::find(args.begin(), args.end(), "--tools");
    REQUIRE(tools != args.end());
    CHECK(*(tools + 1) == "");
    for (const char *flag : {"-p", "--restricted", "--safe-mode", "--strict-mcp-config", "--no-session-persistence"}) CHECK(contains(args, flag));
    CHECK_FALSE(contains(args, data));
}

TEST_CASE("Codex answers through its reply file with every known tool disabled", "[assistant]")
{
    FakeTool   tool("codex", codex({{"reply", good_reply}, {"out", "log"}}));
    const auto reply = ask<CodexCliProvider>(tool, "{\"a\":1}");
    CHECK(reply.error == "");
    CHECK(reply.content == good_content);
    const Json calls = tool.calls();
    REQUIRE(calls.size() == 3);
    CHECK(calls[2]["stdin"] == "Instructies\n{\"a\":1}");
    CHECK(contains(calls[2]["args"], "shell_tool"));
    CHECK(contains(calls[2]["args"], "apps"));
    CHECK_FALSE(contains(calls[2]["args"], "plugins")); // not in this version, Codex would refuse it
    CHECK_FALSE(contains(calls[2]["args"], "new_thing"));
}

template<class Provider> static std::vector<AssistantLimit> measure(const FakeTool &tool, std::uint64_t timeout = 20000)
{
    Provider provider(AssistantProcess::text(tool.exe));
    provider.set_timeout(timeout);
    provider.measure();
    const auto reply = wait(provider);
    CHECK(reply.content.is_null());
    CHECK(workspaces() == 0);
    return provider.limits();
}

TEST_CASE("Claude tells how much of the subscription is used", "[assistant]")
{
    auto report = [](const std::string &limits) {
        return Json{{"usage", {{"out", "{\"type\":\"system\"}\nno json\n{\"type\":\"assistant\",\"usage_report\":{\"rate_limits\":{\"limits\":" + limits + "}}}\n{\"type\":\"result\"}\n"}}}};
    };
    FakeTool   tool("claude", report(R"([{"group":"session","percent":8,"resets_at":"2026-12-30T22:50:00+00:00","scope":null},
        {"group":"weekly","percent":15.5,"resets_at":"2026-12-31T13:00:00.123456Z","scope":null},
        {"group":"weekly","percent":120,"resets_at":"2026-12-31T13:00:00+02:00","scope":{"model":{"display_name":"Fable"},"surface":null}},
        {"group":"weekly","percent":50,"resets_at":null,"scope":{"model":null,"surface":"x"}},
        {"group":"monthly","percent":50}, {"group":"session","percent":"veel"}, 7])" ));

    Json        scenario = load(tool.folder / "scenario.json");
    std::string out = scenario["usage"]["out"];
    for (size_t at; (at = out.find(",\n        ")) != std::string::npos;) out.replace(at, 10, ",");
    scenario["usage"]["out"] = out;
    store(tool.folder / "scenario.json", scenario);

    const auto limits = measure<ClaudeCliProvider>(tool);
    REQUIRE(limits.size() == 3);
    CHECK(limits[0].minutes == 300);
    CHECK(limits[0].used == 8);
    CHECK(limits[0].resets == 1798671000);
    CHECK(limits[0].model == "");
    CHECK(limits[1].minutes == 10080);
    CHECK(limits[1].used == 15.5);
    CHECK(limits[1].resets == 1798722000);
    CHECK(limits[2].used == 100);
    CHECK(limits[2].resets == 0); // another time zone is not guessed
    CHECK(limits[2].model == "Fable");
    // It is a command of the tool: one call, and no question.
    const Json calls = tool.calls();
    REQUIRE(calls.size() == 1);
    CHECK(calls[0]["args"][1] == "/usage");
    CHECK_FALSE(contains(calls[0]["args"], "--disable-slash-commands"));

    for (const char *none : {"null", "[]", "{}", "[{\"percent\":5}]"}) CHECK(measure<ClaudeCliProvider>(FakeTool("claude", report(none))).empty());
    CHECK(measure<ClaudeCliProvider>(FakeTool("claude", {{"usage", {{"out", "Unknown command"}, {"code", 1}}}})).empty());
}

TEST_CASE("Codex tells how much of the subscription is used", "[assistant]")
{
    const std::string hello = "{\"id\":1,\"result\":{}}\n{\"method\":\"status\"}\n";
    auto answer = [&hello](const std::string &limits) { return Json{{"usage", {{"out", hello + "{\"id\":2,\"result\":{\"rateLimits\":" + limits + "}}\n"}}}}; };
    FakeTool   tool("codex", answer(R"({"primary":{"usedPercent":3,"windowDurationMins":300,"resetsAt":1798682407},"secondary":{"usedPercent":11,"windowDurationMins":10080,"resetsAt":null}})"));
    const auto limits = measure<CodexCliProvider>(tool);
    REQUIRE(limits.size() == 2);
    CHECK(limits[0].minutes == 300);
    CHECK(limits[0].used == 3);
    CHECK(limits[0].resets == 1798682407);
    CHECK(limits[1].minutes == 10080);
    CHECK(limits[1].resets == 0);
    const Json calls = tool.calls();
    REQUIRE(calls.size() == 1);
    CHECK(calls[0]["args"] == Json({"app-server"}));
    REQUIRE(calls[0]["feed"].size() == 3);
    CHECK(calls[0]["feed"][0]["method"] == "initialize");
    CHECK(calls[0]["feed"][2]["method"] == "account/rateLimits/read");
    CHECK(load(tool.folder / "ended.json") == true); // it could end by itself

    CHECK(measure<CodexCliProvider>(FakeTool("codex", answer(R"({"primary":{"usedPercent":40,"windowDurationMins":43200},"secondary":null})"))).size() == 1);
    // An older version without the app server, and one that never answers.
    CHECK(measure<CodexCliProvider>(FakeTool("codex", {{"usage", {{"out", hello}}}}), 700).empty());
}

TEST_CASE("The temporary folder can have any letter in its name", "[assistant]")
{
    // As with a user who is called José.
    struct Temporary
    {
#ifdef _WIN32
        const std::wstring old = _wgetenv(L"TMP") ? _wgetenv(L"TMP") : L"";
        void set(const fs::path &path) { _wputenv_s(L"TMP", path.c_str()); }
#else
        const std::string old = std::getenv("TMPDIR") ? std::getenv("TMPDIR") : "";
        void set(const fs::path &path) { set_variable("TMPDIR", path.string()); }
#endif
        const fs::path folder = fs::temp_directory_path() / fs::u8path("assistant Jos\xC3\xA9 \xE6\xB8\xAC " + std::to_string(AssistantProcess::id()));
        Temporary() { fs::create_directories(folder); set(folder); }
        ~Temporary() { std::error_code ignored; set(old); fs::remove_all(folder, ignored); }
    } temporary;
    REQUIRE(fs::equivalent(fs::temp_directory_path(), temporary.folder));
    CHECK(ask<CodexCliProvider>(FakeTool("codex", codex({{"reply", good_reply}, {"out", "log"}}))).error.empty());
    CHECK(ask<ClaudeCliProvider>(FakeTool("claude", claude_ok())).error.empty());
}

TEST_CASE("A photo goes along with one question", "[assistant]")
{
    CHECK(assistant_base64("") == "");
    CHECK(assistant_base64("f") == "Zg==");
    CHECK(assistant_base64("fo") == "Zm8=");
    CHECK(assistant_base64("foobar") == "Zm9vYmFy");
    CHECK(assistant_base64(std::string("\x00\xFF\xFB", 3)) == "AP/7");

    const std::string photo = std::string("\xFF\xD8\xFF\x00 photo", 10);
    auto ask_with = [&photo](AssistantProvider &provider, const std::string &with) {
        provider.start("Instructies", "{\"question\":1}", {}, with);
        const AssistantReply reply = wait(provider);
        CHECK(workspaces() == 0);
        return reply;
    };
    {
        // The result is one line of a stream, between lines about other things.
        const std::string stream = "{\"type\":\"system\"}\n{\"type\":\"result\",\"is_error\":false,\"structured_output\":" + good_reply + "}\nno json\n";
        FakeTool          tool("claude", claude({{"out", stream}}));
        ClaudeCliProvider provider(AssistantProcess::text(tool.exe));
        const auto        reply = ask_with(provider, photo);
        CHECK(reply.error == "");
        CHECK(reply.content == good_content);
        const Json call = tool.calls()[1], message = Json::parse(call["stdin"].get<std::string>());
        CHECK(contains(call["args"], "stream-json"));
        CHECK(message["message"]["content"][0]["source"]["data"] == assistant_base64(photo));
        CHECK(message["message"]["content"][1]["text"] == "{\"question\":1}");
        // The next question goes without it.
        ask_with(provider, {});
        CHECK_FALSE(contains(tool.calls()[3]["args"], "stream-json"));
        CHECK(tool.calls()[3]["stdin"] == "{\"question\":1}");
    }
    {
        FakeTool         tool("codex", codex({{"reply", good_reply}}));
        CodexCliProvider provider(AssistantProcess::text(tool.exe));
        CHECK(ask_with(provider, photo).content == good_content);
        const Json args = tool.calls()[2]["args"];
        const auto image = std::find(args.begin(), args.end(), "--image");
        REQUIRE(image != args.end());
        CHECK((image + 1)->get<std::string>().find("photo.jpg") != std::string::npos);
        CHECK((image + 2)->get<std::string>().rfind("--", 0) == 0); // or the next word would be taken for a photo as well
        ask_with(provider, {});
        CHECK_FALSE(contains(tool.calls()[5]["args"], "--image"));
    }
}

TEST_CASE("Instructions can be longer than a command line", "[assistant]")
{
    std::string instructions = "First \"line\"\n\xC3\xA9 \\";
    while (instructions.size() < 100000) instructions += " more words";
    FakeTool          claude_tool("claude", claude_ok()), codex_tool("codex", codex({{"reply", good_reply}}));
    ClaudeCliProvider claude_provider(AssistantProcess::text(claude_tool.exe));
    CodexCliProvider  codex_provider(AssistantProcess::text(codex_tool.exe));
    for (AssistantProvider *provider : std::initializer_list<AssistantProvider *>{&claude_provider, &codex_provider}) {
        provider->start(instructions, "{}", {});
        const AssistantReply reply = wait(*provider);
        CHECK(reply.error == "");
        CHECK(reply.content == good_content);
        CHECK(workspaces() == 0);
    }
    CHECK((claude_tool.calls()[1]["instructions"] == instructions));
    CHECK((codex_tool.calls()[2]["stdin"] == instructions + "\n{}"));
}

#ifdef _WIN32
static const char *home_variable = "USERPROFILE";
#else
static const char *home_variable = "HOME";
#endif

TEST_CASE("Secrets in the environment stay out of the tools", "[assistant]")
{
    const std::vector<std::string> secrets = {"ANTHROPIC_API_KEY", "ANTHROPIC_AUTH_TOKEN", "CLAUDE_CODE_OAUTH_TOKEN", "OPENAI_API_KEY",
                                                  "CODEX_API_KEY", "BAMBU_STUDIO_MCP_TOKEN", "GITHUB_TOKEN"};
    for (auto key : secrets) set_variable(key, "geheim");
    FakeTool claude_tool("claude", claude_ok()), codex_tool("codex", codex({{"reply", good_reply}}));
    ask<ClaudeCliProvider>(claude_tool);
    ask<CodexCliProvider>(codex_tool);
    for (auto key : secrets) set_variable(key, "");
    for (const Json &calls : {claude_tool.calls(), codex_tool.calls()})
        for (const Json &call : calls) {
            for (auto key : secrets) CHECK_FALSE(contains(call["env"], key));
            CHECK(contains(call["env"], home_variable));
            CHECK(call["files"] == 0); // nothing the slicer has open goes along
            CHECK(call["cwd"].get<std::string>().find("bambu-assistant-") != std::string::npos);
        }
}

TEST_CASE("Nothing is sent without a subscription login", "[assistant]")
{
    auto claude_refuses = [](const char *status, const char *expected) {
        Json scenario = claude_ok();
        scenario["login"] = {{"out", status}, {"code", 1}};
        FakeTool tool("claude", scenario);
        CHECK_THAT(ask<ClaudeCliProvider>(tool).error, Catch::Contains(expected));
        CHECK(tool.calls().size() == 1);
    };
    claude_refuses(R"({"loggedIn":false,"authMethod":"none","apiProvider":"firstParty"})", "Not signed in");
    claude_refuses(R"({"loggedIn":true,"authMethod":"api_key","apiProvider":"firstParty"})", "API key");
    claude_refuses(R"({"loggedIn":true,"authMethod":"claude.ai","apiProvider":"bedrock"})", "external provider");
    claude_refuses("kapot", "not supported");

    auto codex_refuses = [](const Json &login, const Json &features, const char *expected, size_t calls) {
        Json scenario = codex({{"reply", good_reply}});
        scenario["login"] = login;
        scenario["features"] = features;
        FakeTool tool("codex", scenario);
        CHECK_THAT(ask<CodexCliProvider>(tool).error, Catch::Contains(expected));
        CHECK(tool.calls().size() == calls);
    };
    codex_refuses({{"err", "Not logged in\n"}, {"code", 1}}, codex_features, "Not signed in", 1);
    codex_refuses({{"err", "Logged in using an API key - sk-geheim\n"}}, codex_features, "API key", 1);
    codex_refuses(codex_login, {{"out", "onbekend formaat\n"}}, "not supported", 2);
}

TEST_CASE("Model and effort reach the tool, and only plain names do", "[assistant]")
{
    auto value_of = [](const Json &args, const char *flag) {
        const auto it = std::find(args.begin(), args.end(), flag);
        return it == args.end() ? std::string("-") : (it + 1)->get<std::string>();
    };
    const AssistantOptions options{"gpt-6-luna", "high"};
    FakeTool claude_tool("claude", claude_ok()), codex_tool("codex", codex({{"reply", good_reply}, {"err", "Codex v1\nmodel: gpt-6-luna\r\nuser\nmodel: nep\n"}}));
    CHECK(ask<ClaudeCliProvider>(claude_tool, "{}", options).error == "");
    CHECK(ask<CodexCliProvider>(codex_tool, "{}", options).model == "gpt-6-luna");
    for (const Json &args : {claude_tool.calls()[1]["args"], codex_tool.calls()[2]["args"]}) {
        CHECK(value_of(args, "--model") == "gpt-6-luna");
        CHECK(value_of(args, "--effort") == "high");
    }
    FakeTool plain("claude", claude({{"out", R"({"is_error":false,"modelUsage":{"claude-opus-5-6":{}},"structured_output":)" + good_reply + "}"}}));
    CHECK(ask<ClaudeCliProvider>(plain).model == "claude-opus-5-6");
    CHECK(value_of(plain.calls()[1]["args"], "--model") == "-");
    FakeTool headless("codex", codex({{"reply", good_reply}, {"err", "user\nmodel: nep\n"}}));
    CHECK(ask<CodexCliProvider>(headless).model == "");
    CHECK_FALSE(is_assistant_option(std::string("a\0b", 3)));
    for (const char *bad : {"--dangerously-skip-permissions", "-m", "a b", "a\"b", "\xC3\xA9"}) {
        FakeTool tool("claude", claude_ok());
        CHECK(ask<ClaudeCliProvider>(tool, "{}", {bad, ""}).error == "Invalid model choice.");
        CHECK(ask<ClaudeCliProvider>(tool, "{}", {"", bad}).error == "Invalid model choice.");
        CHECK_FALSE(tool.calls().is_array());
    }
}

template<class Provider> static AssistantReply probe(const FakeTool &tool, std::vector<AssistantModel> &models)
{
    Provider provider(AssistantProcess::text(tool.exe));
    provider.probe();
    AssistantReply reply = wait(provider);
    models = provider.models();
    CHECK(workspaces() == 0);
    for (const Json &call : tool.calls()) CHECK_FALSE(call.contains("stdin")); // never asks anything
    return reply;
}

TEST_CASE("A probe reports readiness and models without asking anything", "[assistant]")
{
    std::vector<AssistantModel> models;
    CHECK(probe<ClaudeCliProvider>(FakeTool("claude", claude_ok()), models).error == "");
    CHECK(std::count_if(models.begin(), models.end(), [](const AssistantModel &m) { return !m.warning.empty(); }) == 1);

    Json scenario = codex({});
    scenario["models"] = {{"out", R"({"models":[
        {"slug":"a-1","display_name":"A 1","visibility":"list","supported_reasoning_levels":[{"effort":"ultra"},{"effort":"high"},{"effort":"low"}]},
        {"slug":"geheim","display_name":"X","visibility":"hide"},{"slug":"--fout","visibility":"list"},{"slug":7,"visibility":"list"},"kapot",
        {"slug":"b","visibility":"list","supported_reasoning_levels":"kapot"}]})"}};
    CHECK(probe<CodexCliProvider>(FakeTool("codex", scenario), models).error == "");
    REQUIRE(models.size() == 2);
    CHECK(models[0].label == "A 1");
    CHECK(models[0].efforts == std::vector<std::string>{"low", "high"});
    CHECK(models[1].label == "b");

    scenario["models"] = {{"out", "geen json"}, {"code", 1}};
    CHECK(probe<CodexCliProvider>(FakeTool("codex", scenario), models).error == "");
    CHECK(models.empty());
    scenario["login"] = {{"err", "Not logged in"}, {"code", 1}};
    CHECK(probe<CodexCliProvider>(FakeTool("codex", scenario), models).problem == AssistantProblem::NotSignedIn);
}

TEST_CASE("Failures become readable messages", "[assistant]")
{
    auto claude_error = [](const Json &act) { return ask<ClaudeCliProvider>(FakeTool("claude", claude(act))).error; };
    CHECK_THAT(claude_error({{"out", "geen json"}}), Catch::Contains("No valid answer"));
    CHECK_THAT(claude_error({{"out", R"({"is_error":false,"result":"tekst"})"}}), Catch::Contains("No valid answer"));
    CHECK_THAT(claude_error({{"out", R"({"is_error":true,"subtype":"success","result":"You've hit your session limit"})"}, {"code", 1}}), Catch::Contains("usage limit"));
    CHECK_THAT(claude_error({{"out", R"({"is_error":true,"api_error":"no_credential","result":"Not logged in"})"}, {"code", 1}}), Catch::Contains("Not signed in"));
    CHECK_THAT(claude_error({{"err", "error: unknown option '--restricted'"}, {"code", 1}}), Catch::Contains("Update the CLI"));

    auto codex_error = [](const Json &act) { return ask<CodexCliProvider>(FakeTool("codex", codex(act))).error; };
    CHECK_THAT(codex_error({{"err", "ERROR: The 'x' model is not supported when using Codex"}, {"code", 1}}), Catch::Contains("Choose another model"));
    CHECK_THAT(codex_error({{"reply", "geen json"}}), Catch::Contains("No valid answer"));
    CHECK_THAT(codex_error(Json::object()), Catch::Contains("No valid answer"));
    CHECK_THAT(codex_error({{"err", "ERROR: stream disconnected before completion"}, {"code", 1}}), Catch::Contains("No connection"));
    // Echoed request data does not decide the message, and raw output is never shown.
    CHECK(codex_error({{"err", "user: usage limit 401 geheim"}, {"code", 7}}) == "Codex could not answer the question (code 7).");
}

TEST_CASE("A missing tool is reported", "[assistant]")
{
    const std::string path = AssistantProcess::variable("PATH"), home = AssistantProcess::variable(home_variable);
    set_variable("PATH", std::string(".") + AssistantProcess::path_separator + "relatief");
    set_variable(home_variable, AssistantProcess::text(fs::temp_directory_path() / "bestaat-niet"));
    FakeTool          wrong("other", claude_ok());
    ClaudeCliProvider provider(AssistantProcess::text(wrong.exe)); // exists, but is not claude
    provider.start("i", "{}", {});
    const AssistantReply reply = provider.take();
    set_variable("PATH", path);
    set_variable(home_variable, home);
    CHECK_THAT(reply.error, Catch::Contains("Claude CLI not found"));
    CHECK(reply.problem == AssistantProblem::NotInstalled);
    CHECK(provider.poll() == AssistantProvider::State::Idle);
    CHECK(workspaces() == 0);
}

#ifndef _WIN32
TEST_CASE("A tool is found without the PATH of a terminal", "[assistant]")
{
    // A real tool in a folder of the system would be found first.
    for (const char *folder : {"/usr/local/bin", "/usr/bin", "/home/linuxbrew/.linuxbrew/bin", "/opt/homebrew/bin"})
        for (const char *tool : {"claude", "codex"})
            if (fs::exists(fs::path(folder) / tool)) return;

    const std::string path = AssistantProcess::variable("PATH"), home = AssistantProcess::variable("HOME");
    const fs::path    fake_home = fs::temp_directory_path() / ("assistant home " + std::to_string(AssistantProcess::id()));
    FakeTool          claude_tool("claude", claude_ok()), codex_tool("codex", codex({{"reply", good_reply}}));
    // npm with nvm puts the tool next to its Node.js; the native installers use ~/.local/bin.
    const fs::path nvm = fake_home / ".nvm" / "versions" / "node" / "v24.0.0" / "bin", local = fake_home / ".local" / "bin";
    fs::create_directories(nvm);
    fs::create_directories(local);
    fs::create_symlink(codex_tool.exe, nvm / "codex");
    fs::create_symlink(claude_tool.exe, local / "claude");
    set_variable("PATH", "/usr/bin:/bin");
    set_variable("HOME", AssistantProcess::text(fake_home));
    auto ask_found = [](auto &&provider) {
        provider.start("i", "{}", {});
        return wait(provider);
    };
    const AssistantReply claude_reply = ask_found(ClaudeCliProvider("")), codex_reply = ask_found(CodexCliProvider(""));
    set_variable("PATH", path);
    set_variable("HOME", home);
    std::error_code ignored;
    fs::remove_all(fake_home, ignored);

    CHECK(claude_reply.error == "");
    CHECK(codex_reply.error == "");
    REQUIRE(codex_tool.calls().is_array());
    CHECK(codex_tool.calls()[0]["path"].get<std::string>().rfind(AssistantProcess::text(nvm) + ":", 0) == 0); // for its Node.js
    REQUIRE(claude_tool.calls().is_array());
    CHECK(claude_tool.calls()[0]["path"].get<std::string>().rfind(AssistantProcess::text(local) + ":", 0) == 0);
}

TEST_CASE("The system folders do not depend on text in the program", "[assistant]")
{
    // The AppImage replaces "/usr" in the program, so these come from the C library: /bin:/usr/bin in glibc, more on macOS.
    const auto folders = CliAssistantProvider::system_folders();
    REQUIRE_FALSE(folders.empty());
    CHECK(folders.front() == "/usr/local/bin");
    for (const char *folder : {"/usr/bin", "/bin"}) CHECK(std::find(folders.begin(), folders.end(), folder) != folders.end());
#ifdef __linux__
    CHECK(folders == std::vector<std::string>{"/usr/local/bin", "/usr/bin", "/bin"});
#endif
}
#endif

static void check_child_is_gone(const FakeTool &tool)
{
    const Json pid = load(tool.folder / "child.json");
    REQUIRE(pid.is_number());
#ifdef _WIN32
    HANDLE child = OpenProcess(SYNCHRONIZE, FALSE, pid.get<DWORD>());
    if (!child) return;
    CHECK(WaitForSingleObject(child, 2000) == WAIT_OBJECT_0);
    CloseHandle(child);
#else
    // An ended process can stay listed until the system has cleaned it up.
    auto alive = [&pid] {
#ifdef __APPLE__
        return kill(pid.get<int>(), 0) == 0;
#else
        std::ifstream stream("/proc/" + std::to_string(pid.get<int>()) + "/stat");
        std::string   number, name, state;
        return bool(stream >> number >> name >> state) && state != "Z" && state != "X";
#endif
    };
    for (int i = 0; i < 400 && alive(); ++i) AssistantProcess::pause(5);
    CHECK_FALSE(alive());
#endif
}

TEST_CASE("Saved instructions are kept under a name and checked when read", "[assistant]")
{
    using namespace AssistantSaved;
    Json list = Json::array();
    CHECK(save(list, "  My standard for PETG ", "Set the nozzle to 245\r\nand the bed to 80") == Saved::Added);
    REQUIRE(list.size() == 1);
    CHECK(list[0]["name"] == "My standard for PETG");
    CHECK(list[0]["text"] == "Set the nozzle to 245\nand the bed to 80");

    // The same name, in other letters, replaces the text and keeps the place.
    CHECK(save(list, "Fine", "Layer height 0.12") == Saved::Added);
    CHECK(save(list, "MY STANDARD FOR petg", "Nozzle 250") == Saved::Replaced);
    REQUIRE(list.size() == 2);
    CHECK(list[0]["name"] == "MY STANDARD FOR petg");
    CHECK(list[0]["text"] == "Nozzle 250");
    CHECK(same_name("\xC3\x84RGER", "\xC3\xA4rger")); // capitals outside ASCII too
    CHECK(same_name("\xD4\xB1", "\xD5\xA1"));             // Armenian
    CHECK(same_name("\xD0\x81\xD0\x96", "\xD1\x91\xD0\xB6")); // Cyrillic
    // Names that only look alike stay apart: emoji, dashes, quotes and other punctuation are not letters.
    CHECK_FALSE(same_name("PETG \xF0\x9F\x94\xA5", "PETG \xF0\x9F\xA7\x8A"));
    CHECK_FALSE(same_name("a \xE2\x80\x94 b", "a \xE2\x80\x93 b"));
    CHECK_FALSE(same_name("\xE2\x80\x9Cx\xE2\x80\x9D", "\xE2\x80\x98x\xE2\x80\x99"));
    CHECK_FALSE(same_name("a\xC2\xBF", "a\xC2\xA1"));
    CHECK(save(list, "MY STANDARD FOR petg", "Nozzle 250") == Saved::Same);

    CHECK(save(list, "   ", "text") == Saved::Empty);
    CHECK(save(list, "name", " \n\t ") == Saved::Empty);
    CHECK(save(list, "a\x01" "b\nc", "x") == Saved::Added);
    CHECK(list[2]["name"] == "a b c"); // a name is one line

    CHECK(forget(list, "fine"));
    CHECK_FALSE(forget(list, "fine"));
    CHECK(list.size() == 2);

    // Limits.
    CHECK(tidy_name(std::string(100, 'n')).size() == name_length);
    CHECK(tidy_text(std::string(5000, 't')).size() == text_length);
    CHECK(tidy_name(std::string(70, 'n') + "\xE2\x82\xAC") == std::string(60, 'n'));
    CHECK(tidy_name(std::string(59, 'n') + "\xE2\x82\xAC" + "zz") == std::string(59, 'n') + "\xE2\x82\xAC"); // counted in characters
    CHECK(tidy_name("ok\xFF\xC3") == "ok"); // broken bytes become spaces, and spaces at the end go
    CHECK(tidy_name("\xE2\x80\xAE" "abc") == "abc");                       // a bidirectional override
    CHECK(tidy_name("a\xE2\x80\x8B" "b\xEF\xBB\xBF") == "ab");                  // invisible characters
    CHECK(tidy_name("\xC2\xA0\xC2\xA0").empty());                              // only a no-break space
    CHECK(tidy_name("a\xC2\x85" "b\xE2\x80\xA8" "c") == "a b c");              // C1 control and line separator
    CHECK(save(list, "\xE2\x80\x8B\xE2\x80\x8B", "text") == Saved::Empty);
    Json full = Json::array();
    for (size_t i = 0; i < most; ++i) CHECK(save(full, "n" + std::to_string(i), "t") == Saved::Added);
    CHECK(save(full, "one more", "t") == Saved::Full);
    CHECK(save(full, "N3", "new") == Saved::Replaced);

    // What is stored is read back the same, and what does not fit is left out.
    CHECK(read(write(list)) == list);
    CHECK(read("") == Json::array());
    CHECK(read("[{\"name\":\"a\\q\",\"text\":\"b\"}]") == Json::array()); // not JSON
    CHECK(read("{\"name\":\"a\",\"text\":\"b\"}") == Json::array());
    const Json odd = read(R"([{"name":"a","text":"b"},{"name":"A","text":"c"},{"name":"","text":"d"},{"name":"e"},{"name":5,"text":"f"},"g",{"name":"h","text":"  i  ","extra":1}])");
    CHECK(odd == Json::parse(R"([{"name":"a","text":"b"},{"name":"h","text":"i"}])"));
    Json many = Json::array();
    for (int i = 0; i < 40; ++i) many.push_back({{"name", "n" + std::to_string(i)}, {"text", "t"}});
    CHECK(read(many.dump()).size() == most);
}

TEST_CASE("The print log keeps usable entries and shares only matching ones", "[assistant]")
{
    using namespace AssistantLog;
    auto entry = [](std::int64_t id, const std::string &model, const std::string &filament, const std::string &outcome = "good") {
        return Json{{"id", id}, {"date", "2026-12-30"}, {"outcome", outcome}, {"note", "Stringing at the top"}, {"project", "Flower.3mf"},
                    {"printer", model + " 0.4 nozzle"}, {"model", model}, {"plate_type", "Textured PEI Plate"}, {"process", "0.20mm Standard @BBL A1"},
                    {"filaments", {{{"name", filament}, {"color", "#00AE42"}, {"settings", {{"nozzle_temperature", "220"}}}}}},
                    {"settings", {{"layer_height", "0.2"}}}};
    };
    Json log = Json::array();
    CHECK(add(log, entry(1, "Bambu Lab A1", "Bambu PLA Basic @BBL A1")));
    CHECK_FALSE(add(log, entry(1, "Bambu Lab A1", "Bambu PLA Basic @BBL A1"))); // the same id
    CHECK(add(log, entry(2, "Bambu Lab A1", "Generic PETG @BBL A1", "bad")));
    CHECK(add(log, entry(3, "Bambu Lab X1 Carbon", "Bambu PLA Basic @BBL X1C")));
    CHECK(log.size() == 3);

    // Not usable: an unknown outcome, a missing printer, a bad date or id. Unknown fields go.
    Json odd = entry(4, "Bambu Lab A1", "Bambu PLA Basic");
    odd["outcome"] = "perfect";
    CHECK_FALSE(add(log, odd));
    odd = entry(5, "Bambu Lab A1", "x");
    odd["printer"] = "";
    CHECK_FALSE(add(log, odd));
    odd = entry(6, "Bambu Lab A1", "x");
    odd["date"] = "30-12-2026";
    CHECK_FALSE(add(log, odd));
    odd = entry(-7, "Bambu Lab A1", "x");
    CHECK_FALSE(add(log, odd));
    odd = entry(8, "Bambu Lab A1", "x");
    odd["secret"] = "token";
    odd["settings"]["Bad Key"] = "1";
    odd["settings"]["wall_loops"] = 3; // not a text
    odd["filaments"][0]["color"] = "red;background:url(x)";
    odd["note"] = std::string(400, 'n') + "\xE2\x80\xAE";
    CHECK(add(log, odd));
    const Json &kept = log.back();
    CHECK_FALSE(kept.contains("secret"));
    CHECK(kept["settings"] == Json{{"layer_height", "0.2"}});
    CHECK(kept["filaments"][0]["color"] == "");
    CHECK(kept["note"] == std::string(note_length, 'n'));
    CHECK(forget(log, 8));
    CHECK_FALSE(forget(log, 8));

    // A provider gets the newest entries of the same printer model with a filament of the project, without the project name.
    const Json shared_rows = for_provider(log, "Bambu Lab A1", "", {"Bambu PLA Basic @BBL A1", "Bambu PLA Basic @BBL A1"});
    REQUIRE(shared_rows.size() == 1);
    CHECK(shared_rows[0]["note"] == "Stringing at the top");
    CHECK_FALSE(shared_rows[0].contains("project"));
    CHECK_FALSE(shared_rows[0].contains("id"));
    CHECK(for_provider(log, "Bambu Lab A1", "", {"Generic PETG @BBL A1", "Bambu PLA Basic @BBL A1"}).size() == 2);
    CHECK(for_provider(log, "Bambu Lab A1", "", {"Generic PETG @BBL A1", "Bambu PLA Basic @BBL A1"})[0]["outcome"] == "bad"); // newest first
    CHECK(for_provider(log, "Bambu Lab P1S", "", {"Bambu PLA Basic @BBL P1S"}).empty());
    CHECK(for_provider(log, "", "", {"Bambu PLA Basic @BBL A1"}).empty());
    CHECK(for_provider(log, "Bambu Lab X1 Carbon", "", {"Bambu PLA Basic @BBL A1"}).size() == 1); // the same filament for another printer
    Json many = Json::array();
    for (int i = 1; i <= 30; ++i) add(many, entry(i, "Bambu Lab A1", "Bambu PLA Basic @BBL A1"));
    CHECK(for_provider(many, "Bambu Lab A1", "", {"Bambu PLA Basic @BBL A1"}).size() == shared);

    // Stored and read back the same; the oldest go when there are too many.
    CHECK(read(write(log)) == log);
    CHECK(read("not json") == Json::array());
    CHECK_FALSE(parses("[{\"id\": 1},]"));
    CHECK(parses("[]"));
    CHECK(parses(write(log)));

    // Duplicate ids and rows that are no entry are left out when reading.
    Json stored = Json::array({entry(20, "Bambu Lab A1", "x"), entry(20, "Bambu Lab A1", "y"), 5, "text", nullptr, Json::array()});
    REQUIRE(read(stored.dump()).size() == 1);
    CHECK(read(stored.dump())[0]["filaments"][0]["name"] == "x");

    // An empty value, also one that only had hidden characters, is left out, so that showing it needs no last character.
    odd = entry(21, "Bambu Lab A1", "x");
    odd["settings"]["wall_loops"] = "";
    odd["settings"]["sparse_infill_density"] = "\x01\xE2\x80\x8B";
    odd["filaments"][0]["settings"]["nozzle_temperature"] = " ";
    REQUIRE(add(log, odd));
    CHECK(log.back()["settings"] == Json{{"layer_height", "0.2"}});
    CHECK(log.back()["filaments"][0]["settings"].empty());
    CHECK(forget(log, 21));

    // Ids that the page cannot hold exactly are refused; a slot is kept when it is a real one.
    CHECK_FALSE(add(log, entry((std::int64_t(1) << 53) + 1, "Bambu Lab A1", "x")));
    odd = entry(22, "Bambu Lab A1", "x");
    odd["filaments"][0]["slot"] = 3;
    REQUIRE(add(log, odd));
    CHECK(log.back()["filaments"][0]["slot"] == 3);
    CHECK(forget(log, 22));
    odd["filaments"][0]["slot"] = 99;
    REQUIRE(add(log, odd));
    CHECK(log.back()["filaments"][0]["slot"] == 0);
    CHECK(forget(log, 22));

    // Broken, overlong and surrogate UTF-8 becomes spaces; the rest stays.
    CHECK(tidy("a\xC0\xAF" "b", 10) == "a  b");
    CHECK(tidy("a\xED\xA0\x80" "b", 10) == "a b");
    CHECK(tidy("a\xF0\x9F\x98", 10) == "a");
    CHECK(tidy("caf\xC3\xA9 \xF0\x9F\x98\x80", 10) == "caf\xC3\xA9 \xF0\x9F\x98\x80");

    // No filaments, no entries.
    CHECK(for_provider(log, "Bambu Lab A1", "", {}).empty());

    // A printer of the user has no model; it counts by its own name, never by that of another printer without a model.
    Json own = Json::array();
    Json mine = entry(30, "", "Generic PLA");
    mine["printer"] = "My Voron";
    REQUIRE(add(own, mine));
    mine = entry(31, "", "Generic PLA");
    mine["printer"] = "Other";
    REQUIRE(add(own, mine));
    REQUIRE(add(own, entry(32, "Bambu Lab A1", "Generic PLA")));
    REQUIRE(for_provider(own, "", "My Voron", {"Generic PLA"}).size() == 1);
    CHECK(for_provider(own, "", "My Voron", {"Generic PLA"})[0]["printer"] == "My Voron");
    CHECK(for_provider(own, "", "Bambu Lab A1 0.4 nozzle", {"Generic PLA"}).empty());
    CHECK(for_provider(own, "", "", {"Generic PLA"}).empty());

    // Large entries are limited in size, newest first, so that they do not push the project out.
    Json big = Json::array();
    for (int i = 1; i <= shared; ++i) {
        Json row = entry(i, "Bambu Lab H2D", "Bambu PLA Basic @BBL H2D");
        row["note"] = std::string(note_length, 'n');
        for (int k = 0; k < 40; ++k) row["settings"]["setting_" + std::to_string(k)] = std::string(40, 'v');
        for (int f = 1; f < 16; ++f) {
            Json filament = row["filaments"][0];
            filament["name"] = "Other filament " + std::to_string(f);
            for (int k = 0; k < 20; ++k) filament["settings"]["filament_" + std::to_string(k)] = std::string(40, 'v');
            row["filaments"].push_back(filament);
        }
        REQUIRE(add(big, row));
    }
    const Json limited = for_provider(big, "Bambu Lab H2D", "", {"Bambu PLA Basic @BBL H2D"});
    CHECK(limited.size() >= 1);
    CHECK(limited.size() < shared);
    CHECK(limited.dump().size() <= room);
    CHECK_FALSE(limited[0].contains("id"));
    CHECK(limited[0]["filaments"].size() == 16);
    CHECK(limited[0]["filaments"][0].contains("settings"));
    CHECK_FALSE(limited[0]["filaments"][1].contains("settings")); // another filament
    CHECK(for_provider(big, "Bambu Lab H2D", "", {"Bambu PLA Basic @BBL H2D"}, 100).empty());
    Json full = Json::array();
    for (size_t i = 1; i <= most + 5; ++i) add(full, entry(std::int64_t(i), "Bambu Lab A1", "x"));
    CHECK(full.size() == most);
    CHECK(full.front()["id"] == 6);
    CHECK(read(write(full)).size() == most);
    CHECK(base_name("Bambu PLA Basic @BBL A1") == "Bambu PLA Basic");
    CHECK(tidy("a\nb\x01" "c", 10) == "a b c");
}

TEST_CASE("Texts can be translated without a value taking over a later place", "[assistant]")
{
    CHECK(assistant_text("%s CLI not found. %s", {"%s", "Install it."}) == "%s CLI not found. Install it.");
    assistant_translator = [](const char *) { return std::string("%2 vertaald: %s"); };
    CHECK(assistant_text("x %s", {"Claude"}) == "%2 vertaald: Claude");
    assistant_translator = nullptr;
}

TEST_CASE("Cancel and time-out stop the whole process tree", "[assistant]")
{
    FakeTool          tool("claude", claude({{"sleep", 30000}, {"spawn_child", true}}));
    ClaudeCliProvider provider(AssistantProcess::text(tool.exe));
    provider.start("i", "{}", {});
    auto wait_for_child = [&] {
        for (int i = 0; i < 1000 && !load(tool.folder / "child.json").is_number(); ++i) {
            CHECK(provider.poll() == AssistantProvider::State::Running);
            AssistantProcess::pause(5);
        }
    };
    wait_for_child();
    CHECK(workspaces() == 1);
    provider.cancel();
    CHECK(provider.poll() == AssistantProvider::State::Idle);
    CHECK(workspaces() == 0);
    check_child_is_gone(tool);

    fs::remove(tool.folder / "child.json");
    provider.set_timeout(1500);
    provider.start("i", "{}", {});
    wait_for_child();
    CHECK_THAT(wait(provider).error, Catch::Contains("Time-out"));
    CHECK(workspaces() == 0);
    check_child_is_gone(tool);
}

// Uses the real tools and your own subscription. Run it on request: assistant_provider_tests [live]
TEST_CASE("Live question", "[.][live]")
{
    for (const auto &entry : assistant_providers()) {
        INFO(entry.name);
        auto provider = entry.create({});
        provider->probe();
        while (provider->poll() == AssistantProvider::State::Running) AssistantProcess::pause(20);
        const auto status = provider->take();
        CHECK(status.error == "");
        std::cout << entry.name << " modellen:";
        for (const auto &model : provider->models()) std::cout << " " << model.id << "(" << model.efforts.size() << ")";
        std::cout << "\n";
        provider->start("Antwoord kort in het Nederlands.", R"({"question":"Stel voor om deel 1 van object 0 te verwijderen."})", {{}, "low"});
        while (provider->poll() == AssistantProvider::State::Running) AssistantProcess::pause(50);
        const auto reply = provider->take();
        std::cout << entry.name << ": " << reply.model << " " << reply.error << reply.content.dump() << "\n";
        CHECK(reply.error == "");
        CHECK(reply.content["actions"][0]["parts"] == Json({1}));
    }
}

static int run(const std::vector<std::string> &args, const std::function<int()> &tests)
{
    const fs::path self = self_path();
    return self.stem() == "claude" || self.stem() == "codex" ? fake_cli(self, args) : tests();
}

#ifdef _WIN32
int wmain(int argc, wchar_t **argv)
#else
int main(int argc, char **argv)
#endif
{
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) args.push_back(AssistantProcess::text(argv[i]));
    return run(args, [&] { return Catch::Session().run(argc, argv); });
}

TEST_CASE("Colours get their usual name", "[AssistantProvider]")
{
    const std::vector<std::pair<std::string, std::string>> names = {
        {"#FFC12F", "yellow"}, {"#FFFF00", "yellow"}, {"#FF0000", "red"}, {"#C12E1F", "red"}, {"#0000FF", "blue"}, {"#0A2989", "blue"}, {"#00FF00", "green"},
        {"#00AE42", "green"}, {"#FF6A13", "orange"}, {"#FFFFFF", "white"}, {"#000000", "black"}, {"#161616", "black"}, {"#8E9089", "grey"}, {"#9D432C", "brown"},
        {"#F5547C", "pink"}, {"#EC008C", "pink"}, {"#5E43B7", "purple"}, {"#F7E6DE", "white"}, {"#00FFFFFF", "turquoise"}, {"", ""}, {"red", ""}, {"#12", ""}, {"#GG0000", ""}};
    for (const auto &[code, name] : names) {
        INFO(code);
        CHECK(colour_name(code) == name);
    }
}

TEST_CASE("What a setting is goes apart from its value", "[AssistantProvider]")
{
    using Json    = nlohmann::json;
    Json settings = {{"wall_loops", {{"name", "Walls"}, {"min", 0}, {"per_part", true}, {"default", "2"}, {"value", "4"}}}, {"rare", {{"value", "0"}}}};
    const Json info = take_setting_info(settings);
    CHECK(settings == Json{{"wall_loops", "4"}, {"rare", "0"}});
    CHECK(info == Json{{"wall_loops", {{"name", "Walls"}, {"min", 0}, {"per_part", true}, {"default", "2"}}}, {"rare", Json::object()}});
    // Another value leaves the fixed part as it was, or the cache of the provider would not hold. One at its default is not sent.
    Json other = {{"wall_loops", {{"name", "Walls"}, {"min", 0}, {"per_part", true}, {"default", "2"}, {"value", "2"}}}, {"rare", {{"value", "1"}}}};
    CHECK(take_setting_info(other) == info);
    CHECK(other == Json{{"rare", "1"}});
    Json none = Json::object();
    CHECK(take_setting_info(none) == Json::object());
}

TEST_CASE("Only what is mostly empty can be left out of an answer", "[AssistantProvider]")
{
    using Json        = nlohmann::json;
    const Json schema = Json::parse(AssistantProvider::short_contract()), &action = schema["properties"]["actions"]["items"];
    CHECK(action["properties"].size() == 10);
    CHECK(action["required"] == Json{"type", "objects", "parts", "setting", "value"});
    CHECK(action["properties"]["pieces"]["items"]["required"] == Json{"shape", "size", "at"});

    auto reply = [](const Json &action) { return normalize_assistant_reply({{"answer", "ok"}, {"direct", true}, {"actions", {action}}, {"next", ""}}); };
    const Json shortest = {{"type", "set"}, {"objects", {1}}, {"parts", Json::array()}, {"setting", "wall_loops"}, {"value", "3"}};
    const auto read     = reply(shortest);
    REQUIRE(read.error.empty());
    CHECK(read.content["actions"][0]["x"] == 0);
    CHECK(read.content["actions"][0]["variant"] == 0);
    for (const char *key : {"type", "objects", "parts", "setting", "value"}) {
        Json without = shortest;
        without.erase(key);
        CHECK(!reply(without).error.empty());
    }
}

TEST_CASE("The limits of a filament setting stay with its value", "[AssistantProvider]")
{
    using Json    = nlohmann::json;
    Json profiles = {{{"profile", "PLA"}, {"settings", {{"temp", {{"name", "Nozzle"}, {"unit", "C"}, {"min", 190}, {"value", "220"}}}}}},
                     {{"profile", "PETG"}, {"settings", {{"temp", {{"name", "Nozzle"}, {"unit", "C"}, {"min", 220}, {"value", "250"}}}, {"fan", {{"name", "Fan"}, {"value", "1"}}}}}}};
    CHECK(take_filament_info(profiles) == Json{{"temp", {{"name", "Nozzle"}, {"unit", "C"}}}, {"fan", {{"name", "Fan"}}}});
    CHECK(profiles[0]["settings"] == Json{{"temp", {{"min", 190}, {"value", "220"}}}});
    CHECK(profiles[1]["settings"] == Json{{"temp", {{"min", 220}, {"value", "250"}}}, {"fan", {{"value", "1"}}}});
}

TEST_CASE("A copy of an object is only told by where it is", "[AssistantProvider]")
{
    using Json = nlohmann::json;
    auto cube  = [](int index, const char *name, double x, bool selected) {
        return Json{{"index", index}, {"name", name}, {"plate", 1}, {"position_mm", {x, 5}}, {"instances", 1}, {"size_mm", {10, 10, 10}},
                    {"parts", {{{"index", 0}, {"name", "Cube"}, {"solid", true}, {"selected", selected}, {"slot", 1}, {"slots", {1}}}}}};
    };
    Json objects = {cube(0, "Cube", 10, false), cube(1, "Cube", 30, false), cube(2, "Other", 50, false), cube(3, "Cube", 70, true)};
    objects.push_back(cube(4, "Cube", 90, false));
    objects[4]["parts"][0]["slots"] = {1, 2}; // painted
    objects[4]["instances"]         = 2;
    shorten_objects(objects);
    CHECK(objects[0] == Json{{"index", 0}, {"name", "Cube"}, {"plate", 1}, {"position_mm", {10, 5}}, {"size_mm", {10, 10, 10}}, {"parts", {{{"index", 0}, {"name", "Cube"}, {"slot", 1}}}}});
    CHECK(objects[1] == Json{{"index", 1}, {"same_as", 0}, {"position_mm", {30, 5}}});
    CHECK(objects[2] == Json{{"index", 2}, {"same_as", 0}, {"name", "Other"}, {"position_mm", {50, 5}}});
    CHECK(objects[3]["parts"][0]["selected"] == true); // what "this" means has to stay clear
    CHECK(!objects[4].contains("same_as"));
    CHECK(objects[4]["parts"][0]["slots"] == Json{1, 2});
    CHECK(objects[4]["instances"] == 2);

    Json checks = {{{"object", 0}, {"overhang_mm2", 3}}, {{"object", 1}, {"overhang_mm2", 3}}, {{"object", 2}, {"overhang_mm2", 4}}};
    shorten_checks(checks);
    CHECK(checks == Json{{{"object", 0}, {"overhang_mm2", 3}}, {{"object", 1}, {"same_as", 0}}, {{"object", 2}, {"overhang_mm2", 4}}});
}

TEST_CASE("Of an earlier print only what is different now goes along", "[AssistantProvider]")
{
    using Json = nlohmann::json;
    Json log   = {{{"note", "good"}, {"settings", {{"walls", "2"}, {"infill", "15%"}}}, {"filaments", {{{"name", "PLA"}, {"settings", {{"temp", "220"}, {"bed", "60"}}}}, {{"name", "Gone"}, {"settings", {{"temp", "220"}}}}, {{"name", "PETG"}}}}}};
    shorten_log(log, {{"walls", "3"}, {"infill", "15%"}}, {{"PLA", {{"temp", "220"}, {"bed", "55"}}}}, {{"infill", "10%"}, {"seam", "back"}});
    CHECK(log[0]["not_recorded"] == Json{"seam"}); // or it would seem to be the same as now
    CHECK(log[0]["settings"] == Json{{"walls", "2"}});
    CHECK(log[0]["filaments"][0]["settings"] == Json{{"bed", "60"}});
    CHECK(log[0]["filaments"][1]["settings"] == Json{{"temp", "220"}});
    CHECK(log[0]["note"] == "good");
}

TEST_CASE("Only a complete hex code is a colour", "[AssistantProvider]")
{
    std::string code;
    CHECK((parse_assistant_colour("#00ae42", code) && code == "#00AE42"));
    CHECK((parse_assistant_colour("#FFFFFF", code) && code == "#FFFFFF"));
    for (const char *bad : {"", "green", "00AE42", "#00AE4", "#00AE42FF", "#00AE4G", " #00AE42", "#0AE"}) {
        INFO(bad);
        CHECK_FALSE(parse_assistant_colour(bad, code));
    }
}

TEST_CASE("The pieces of a drawing are checked one by one", "[AssistantProvider]")
{
    const Json petal = {{"shape", "outline"}, {"hole", false}, {"slot", 2}, {"size", {0, 0, 3}}, {"at", {0, 0, 0}}, {"turn", {0, 0, 0}}, {"taper", 0}, {"corner", 0}, {"round", 1.2}, {"count", 7}, {"points", {0, 0, 14, 5, 14, -5}}, {"smooth", true}, {"text", ""}, {"part", "Bloem"}};
    auto drawn = [](const Json &pieces) {
        const Json action = {{"type", "design"}, {"objects", Json::array()}, {"parts", Json::array()}, {"setting", ""}, {"value", "Flower"}, {"x", 0}, {"y", 0}, {"z", 0}, {"variant", 0}, {"pieces", pieces}};
        return normalize_assistant_reply({{"answer", "x"}, {"direct", true}, {"actions", {action}}});
    };
    auto with = [&petal](const char *key, const Json &value) { Json piece = petal; piece[key] = value; return piece; };

    const auto good = drawn({petal, with("hole", true)});
    REQUIRE(good.error.empty());
    const Json &pieces = good.content["actions"][0]["pieces"];
    REQUIRE(pieces.size() == 2);
    CHECK(pieces[0] == petal);
    CHECK(pieces[1]["hole"] == true); // in the same order

    // What does not apply may be missing, and what cannot be is limited.
    const auto short_one = drawn({{{"shape", "box"}, {"size", {5, 5}}, {"taper", 400}, {"round", -2}}});
    REQUIRE(short_one.error.empty());
    const Json &box = short_one.content["actions"][0]["pieces"][0];
    CHECK(box["size"] == Json({5, 5, 0}));
    CHECK(box["at"] == Json({0, 0, 0}));
    CHECK(box["taper"] == 100);
    CHECK(box["round"] == 0);
    CHECK(box["part"] == "");

    CHECK_FALSE(drawn(Json::array()).error.empty());
    CHECK_FALSE(drawn("box").error.empty());
    CHECK_FALSE(drawn(Json(std::vector<Json>(81, petal))).error.empty());
    CHECK_FALSE(drawn(Json(std::vector<Json>(6, with("count", 72)))).error.empty()); // more than 400 together
    for (const auto &wrong : {with("shape", "mesh"), with("hole", 1), with("slot", -1), with("count", 73), with("count", 1.5), with("size", {1, 2, 3, 4}), with("size", {1, "2", 3}), with("at", {0, 0, 5000}),
                              with("points", {1, 2, 3}), with("points", Json(std::vector<int>(402, 1))), with("points", {1, nullptr}), with("round", "big"), with("text", std::string(200, 'a')), with("part", 1), with("part", std::string(200, 'a')), Json("box")})
        CHECK_FALSE(drawn({petal, wrong}).error.empty());

    // Every other action goes without them.
    const Json other = {{"type", "arrange"}, {"objects", Json::array()}, {"parts", Json::array()}, {"setting", ""}, {"value", ""}, {"x", 0}, {"y", 0}, {"z", 0}, {"variant", 0}, {"pieces", Json::array()}};
    CHECK_FALSE(normalize_assistant_reply({{"answer", "x"}, {"direct", true}, {"actions", {other}}}).content["actions"][0].contains("pieces"));
}
