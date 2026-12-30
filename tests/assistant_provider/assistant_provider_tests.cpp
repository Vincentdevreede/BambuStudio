#define CATCH_CONFIG_RUNNER
#include <catch2/catch.hpp>
#include "slic3r/GUI/AssistantProviders.hpp"
#include "slic3r/GUI/AssistantLog.hpp"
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
    const std::string first = args.empty() ? "" : args[0];
    const std::string step  = first == "auth" || first == "login" ? "login" : first == "features" ? "features" : first == "debug" ? "models" : "ask";
    if (step == "ask") call["stdin"] = std::string(std::istreambuf_iterator<char>(std::cin), {});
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
static const Json        good_content = Json::parse(R"({"answer":"Prima","direct":true,"actions":[{"type":"remove","objects":[0],"parts":[1,2],"setting":"","value":"","x":0.0,"y":0.0,"z":0.0,"variant":0}]})");
static const Json        claude_login = {{"out", R"({"loggedIn":true,"authMethod":"claude.ai","apiProvider":"firstParty"})"}};
static const Json        codex_login  = {{"err", "Logged in using ChatGPT\n"}};
static const Json        codex_features = {{"out", "apps                 stable             true\nshell_tool           stable             true\nnew_thing            stable             true\n"}};

static Json claude(const Json &ask) { return {{"login", claude_login}, {"ask", ask}}; }
static Json codex(const Json &ask) { return {{"login", codex_login}, {"features", codex_features}, {"ask", ask}}; }
static Json claude_ok() { return claude({{"out", R"({"type":"result","subtype":"success","is_error":false,"structured_output":)" + good_reply + "}"}}); }

static bool contains(const Json &list, const std::string &value) { return std::find(list.begin(), list.end(), value) != list.end(); }

TEST_CASE("Only a question that orders an action can have it carried out at once", "[assistant]")
{
    // Bambu Studio runs in the locale of the user, not in the "C" locale of a test.
    struct Locale { std::string old = setlocale(LC_CTYPE, nullptr); Locale() { setlocale(LC_CTYPE, ".1252"); } ~Locale() { setlocale(LC_CTYPE, old.c_str()); } } locale;
    for (const char *order : {"Verwijder het blauwe onderdeel", "kun je Hart VERWIJDEREN?", "Haal de bloem weg.", "Het hart mag eraf", "delete the red part", "Remove Hart", "Get rid of the flower"}) {
        INFO(order);
        CHECK(asks_for("remove", order));
    }
    const std::vector<std::string> infill = {"infill", "vulling"};
    const std::vector<std::pair<const char *, const char *>> orders = {
        {"set", "Zet de infill op 30%"}, {"set", "Maak de vulling 0.2 mm. Dank je"}, {"rotate", "Draai de bloem een kwartslag"}, {"rotate", "Zet hem op zijn kop"},
        {"arrange", "kun je alles schikken?"}, {"arrange", "Zet alles netjes neer"}, {"orient", "Ori\xC3\xABnteer de bloem"}, {"slice", "Slice dit"}, {"slice", "Hoi, kun je dit slicen?"},
        {"scale", "make it 20% bigger"}, {"scale", "Maak de bloem 30 mm hoog"}, {"move", "Schuif het hart naar links"}, {"copy", "Maak 2 kopie\xC3\xABn"}, {"copy", "Dupliceer het hart"},
        {"filament", "Maak het blad rood"}, {"bed", "Gebruik de gladde PEI-plaat"}, {"profile", "Gebruik PLA Matte"}, {"plate", "Zet de kopie op een nieuw printbed"},
        {"slice", "Wat is dit? Slice het maar."}};
    for (const auto &[type, order] : orders) {
        INFO(type << ": " << order);
        CHECK(asks_for(type, order, type == std::string("set") ? infill : std::vector<std::string>()));
        CHECK_FALSE(asks_for("remove", order)); // changing something is no permission to remove
    }
    // An order for one thing is no permission for another.
    const std::vector<std::pair<const char *, const char *>> different = {
        {"set", "Draai de bloem een kwartslag"}, {"set", "Zet de laaghoogte op 0,16"}, {"slice", "Zet de infill op 30%"}, {"scale", "Verplaats de bloem"}, {"rotate", "Maak 2 kopie\xC3\xABn"},
        {"copy", "Draai de bloem"}, {"arrange", "Slice dit"}, {"filament", "Zet de infill op 30%"}, {"bed", "Maak het blad rood"}, {"remove", "Haal de support weg"}, {"unknown", "Zet de infill op 30%"}};
    for (const auto &[type, order] : different) {
        INFO(type << ": " << order);
        CHECK_FALSE(asks_for(type, order, type == std::string("set") ? infill : std::vector<std::string>()));
    }
    // Nor is saying that it must not happen.
    for (const char *forbidden : {"Do not remove the red part", "Don't move the flower", "Don\xE2\x80\x99t delete the lid, please", "Never remove the base", "Remove nothing", "Remove no parts", "I got rid of the flower", "Verwijder het rode deel niet", "Verwijder geen onderdelen",
                                  "Schuif de bloem niet naar links", "Niet slicen", "Zet de infill niet op 30%", "Maak hem groter, maar verwijder het hart niet"}) {
        INFO(forbidden);
        for (const char *type : {"remove", "move", "slice", "scale", "rotate", "filament"}) CHECK_FALSE(asks_for(type, forbidden));
        CHECK_FALSE(asks_for("set", forbidden, infill));
    }
    CHECK_FALSE(asks_for("support", "Verwijder de supportblokkers niet"));
    CHECK_FALSE(asks_for("support", "Don't remove the support blockers"));
    CHECK(asks_for("support", "Zet geen support in het gat"));
    CHECK(asks_for("support", "Don't put supports in the hole"));
    CHECK(asks_for("set", "Zet geen infill, dus 0%", infill));
    CHECK(asks_for("slice", "Slice het nu"));
    CHECK(asks_for("scale", "Pas de schaal aan naar 80%"));
    // An ordinary word can start like a verb in another language.
    for (const char *other : {"Make the tires bigger", "Make the left part quite a bit smaller", "Make the borders of the box thicker", "Maak de banden groter", "Zet de titel op de voorkant", "Give the elephant a tail", "Make the sterling part taller",
                              "Turn the quilt over", "Scale the tiramisu box to 80%", "Move the suppressor to the left"}) {
        INFO(other);
        CHECK_FALSE(asks_for("remove", other));
    }
    // Asking about something is no order.
    for (const char *asked : {"Welke infill gebruik ik?", "Hoeveel infill moet ik gebruiken?", "Is het slim om de infill te verhogen?", "Moet ik de infill verlagen?", "Kan ik de infill verhogen?", "Should I increase the infill?", "What if I set the infill to 10%?"}) {
        INFO(asked);
        CHECK_FALSE(asks_for("set", asked, infill));
    }
    for (const char *other : {"", "Welke kleur heeft elk onderdeel?", "Hoeveel wegen de onderdelen?", "Beweegt het hart?", "Hoe lang duurt deze print?", "Wat maakt deze print sterker?", "Ik heb het oude onderdeel al verwijderd.", "I already removed the old part.", "I removed the old part"}) {
        INFO(other);
        CHECK_FALSE(asks_for("remove", other));
        CHECK_FALSE(asks_for("set", other, infill));
    }
}

TEST_CASE("Mirroring, renaming, splitting and merging are orders of their own", "[assistant]")
{
    const std::vector<std::pair<const char *, const char *>> orders = {
        {"mirror", "Spiegel de linker schoen"}, {"mirror", "Kun je de houder spiegelen?"}, {"mirror", "Maak een spiegelbeeld van het model"}, {"mirror", "Mirror the bracket"},
        {"rename", "Hernoem de kubus naar Deksel"}, {"rename", "Noem dit onderdeel Handvat"}, {"rename", "Geef het object de naam Voet"}, {"rename", "Rename the cube to Lid"}, {"rename", "Change the name of this part to Handle"},
        {"split", "Splits het model in losse objecten"}, {"split", "Maak van de poppetjes aparte objecten"}, {"split", "Split this into separate objects"}, {"split", "Could you separate the figures?"},
        {"merge", "Voeg de twee objecten samen"}, {"merge", "Voeg de drie objecten weer samen en noem het Roos"}, {"merge", "Combineer het handvat en het deksel"}, {"merge", "Merge both objects"}, {"merge", "Make it a single object"}};
    for (const auto &[type, order] : orders) {
        INFO(type << ": " << order);
        CHECK(asks_for(type, order));
        CHECK_FALSE(asks_for("remove", order));
    }
    for (const char *other : {"Welke naam heeft dit onderdeel?", "The name is wrong.", "Is dit model gespiegeld?", "What is the name of the blue part?", "Zijn dit losse onderdelen?", "Why are these parts separate?",
                              "Dit is een groep van drie poppetjes.", "This is a group of three figures.", "Het model bestaat uit losse delen.", "Ik heb ze gisteren samengevoegd.", "Can this be printed well?", "Verwijder het deksel"}) {
        INFO(other);
        for (const char *type : {"mirror", "rename", "split", "merge"}) CHECK_FALSE(asks_for(type, other));
    }
    // An order about something else is no permission for these.
    for (const char *other : {"Set the infill of all objects to 30%", "Make the parts stronger", "Put them closer together", "Use a single wall", "Zet alle losse onderdelen op 30%", "Maak de losse objecten groter",
                              "Maak de spiegel groter", "Zet ze dichter bij elkaar", "Maak de naad netjes", "Make the separate objects larger", "Drehe alle Teile um 90 Grad", "Mach die Teile stabiler", "Schneide es mit Verbindungsstiften durch",
                              "Mach den Spiegel gr\xC3\xB6\xC3\x9F" "er", "Zwi\xC4\x99ksz rozdzielczo\xC5\x9B\xC4\x87", "Agrandis l'assemblage", "Imposta il fondo su 5 strati"}) {
        INFO(other);
        for (const char *type : {"mirror", "rename", "split", "merge"}) CHECK_FALSE(asks_for(type, other));
    }
    // Finer layers between two heights go by the words of the setting.
    CHECK(asks_for("set", "Maak de lagen bovenaan fijner, 0,12", {"laag", "lagen"}, "layer_height"));
}

TEST_CASE("Support at a place and cutting are orders of their own", "[assistant]")
{
    for (const char *order : {"Zet supports onder de kin.", "Kun je de schroefgaten vrijhouden van support?", "Alleen onder de vleugels supports genereren.",
                              "Aan de achterkant geen support graag.", "Blokkeer rechts alle supports vanaf 28 mm hoogte.", "Haal die supportblokkers maar weer weg.",
                              "Put supports under the chin.", "Could you keep the screw holes clear of supports?", "Generate supports beneath the wings only.",
                              "No supports on the back, please.", "Block supports on the right above 28 mm.", "Get rid of all the support blockers."}) {
        INFO(order);
        CHECK(asks_for("support", order));
        CHECK_FALSE(asks_for("remove", order)); // it is about the support, not about an object
    }
    for (const char *order : {"Snij het model door op 41 mm hoogte.", "Zou je de voet van het beeldje kunnen losmaken?", "In de lengte in drie stukken verdelen.",
                              "Onderaan 5 mm eraf graag.", "Hak 'm doormidden en zet er paspennen in.", "Maak een verticale snede door het midden van de vaas.",
                              "Slice the model across at a height of 37 mm.", "Could you separate the base from the statue?", "Divide lengthwise into three sections.",
                              "Chop it in two and throw in some alignment pins.", "Make a vertical cut down the center of the helmet."}) {
        INFO(order);
        CHECK(asks_for("cut", order));
        CHECK_FALSE(asks_for("remove", order));
    }
    for (const char *other : {"Waar komen straks de supports te staan?", "Waarom zit er support in dat gat?", "Onder het handvat staan al supports.",
                              "De vorige keer kreeg ik de supports er nauwelijks af.", "Heeft dit overhangende stukje eigenlijk support nodig?",
                              "Is het handig om dit model op te delen?", "Waar loopt het snijvlak nu precies?", "De behuizing bestaat al uit twee helften.",
                              "Ik heb gisteren te veel van de onderkant afgesneden.", "Passen de delen na het doorsnijden nog op elkaar?", "Where will the slicer put supports?",
                              "Why is there support material inside the socket?", "The handle already has supports underneath it.",
                              "I had a hard time removing the supports last time.", "Does this overhang even need support?", "Would it be better to cut this into smaller pieces?",
                              "Where exactly is the cutting plane?", "The enclosure is already split down the middle.", "I accidentally trimmed too much off the bottom.",
                              "Will the two halves line up after the cut?"}) {
        INFO(other);
        for (const char *type : {"support", "cut", "remove"}) CHECK_FALSE(asks_for(type, other));
    }
    // Words of one language that look like a word of another one.
    for (const char *other : {"Geen support nodig in het gat?", "No supports needed here?", "Alleen support onder de arm?", "Via Bambu Handy kan ik de print ook starten.", "Het blokje staat te ver naar links.",
                              "The block looks too small.", "This block is heavy.", "Der Block steht zu weit links.", "The parts are separate.", "The coupling fits well.", "The irises are blue.", "The cable is cut.",
                              "I like the division of the colours.", "La pieza est\xC3\xA1 fuera de la placa.", "Il blocco \xC3\xA8 troppo piccolo."}) {
        INFO(other);
        for (const char *type : {"support", "cut", "remove"}) CHECK_FALSE(asks_for(type, other));
    }
    // An amount to take off is a cut, but a size in a name is not.
    for (const char *order : {"Verwijder het 10 mm blokje", "Haal de kubus van 20 mm weg", "Delete the 5 mm pin", "Remove the left hammer", "Entferne die linke Klammer", "ลบลูกบาศก์ 10 มม."}) {
        INFO(order);
        CHECK(asks_for("remove", order));
    }
    for (const char *order : {"Remove 5 mm from the left side", "Verwijder 5 mm van de linkerkant", "Entferne 5 mm von der linken Seite", "ลบ 5 มม. จากด้านซ้าย", "左側から5mm削除して", "Haal 3 mm van de achterkant weg"}) {
        INFO(order);
        CHECK_FALSE(asks_for("remove", order));
    }
    // The top layers are a setting.
    for (const char *order : {"Set the top shell layers to 5", "Maak de bovenste lagen 5", "Setze die oberen Schichten auf 5"}) {
        INFO(order);
        CHECK_FALSE(asks_for("cut", order));
    }
}

// The sentences come from sentences.json. Not every order has to be recognised, the user confirms the others,
// but a question or a remark may never pass for an order.
TEST_CASE("Orders are recognised in every language", "[assistant]")
{
    const std::map<std::string, std::string> settings = {{"set_infill", "sparse_infill_density"}, {"set_layer_height", "layer_height"}, {"set_walls", "wall_loops"}, {"set_support", "enable_support"}};
    auto ordered = [&](const std::string &type, const std::string &sentence) {
        const auto it = settings.find(type);
        if (type == "text") { // the text that the sentence asks for, or one that the user did not write
            for (const char *text : {"Vincent", "Emma", "Bonjour", "Hola", "Salut", "Hej", "Ahoj", "Cześć", "Привіт", "Привет", "Szia", "Γεια", "Merhaba", "안녕", "สวัสดี", "Xin chào", "Halo"})
                if (sentence.find(text) != std::string::npos) return asks_for(type, sentence, {text});
            return asks_for(type, sentence, {"Made by the best"});
        }
        return it == settings.end() ? asks_for(type, sentence) : asks_for("set", sentence, {}, it->second);
    };
    const Json languages = load(fs::path(ASSISTANT_TEST_DATA) / "sentences.json");
    CHECK(languages.size() == assistant_words().size());
    for (const auto &[language, sentences] : languages.items()) {
        INFO(language);
        int total = 0, recognised = 0;
        for (const auto &[type, orders] : sentences["orders"].items())
            for (const std::string order : orders) {
                INFO(type << ": " << order);
                ++total;
                recognised += ordered(type, order);
                if (type != "remove") CHECK_FALSE(asks_for("remove", order));
                // Nor does an order allow one of these when it is about something else. Cutting and splitting share words, and so do a text and a name.
                CHECK_FALSE(asks_for("text", order, {"Made by the best"}));
                for (const char *other : {"mirror", "rename", "split", "merge"})
                    if (type != other && !(type == "cut" && other == std::string("split")) && !(type == "text" && other == std::string("rename"))) {
                        INFO(other);
                        CHECK_FALSE(asks_for(other, order));
                    }
            }
        CHECK(recognised * 100 >= total * 90);
        for (const std::string forbidden : sentences["forbidden"])
            for (const auto &[type, orders] : sentences["orders"].items()) {
                if (type == "compare") continue; // changes nothing
                INFO(type << ": " << forbidden);
                CHECK_FALSE(ordered(type, forbidden));
            }
        for (const std::string question : sentences["questions"])
            for (const auto &[type, orders] : sentences["orders"].items()) {
                if (type == "compare") continue; // changes nothing
                INFO(type << ": " << question);
                CHECK_FALSE(ordered(type, question));
            }
    }
    // Words that also exist in Dutch or English, or that look like "not", do not get in the way of an order.
    for (const auto &[type, order] : std::vector<std::pair<const char *, const char *>>{{"remove", "Lösche alle blauen Teile"}, {"rotate", "Dreh alle Teile um 90 Grad"}, {"remove", "Elimina alle Teile"}, {"remove", "Supprime la pièce dont le nom est Hart"},
                                                                                        {"remove", "Quite la pieza azul"}, {"move", "Mets la pièce à part, déplace-la à gauche"}, {"remove", "Bạn xóa phần màu xanh được không?"},
                                                                                        {"rotate", "Gira a carcaça 90 graus no eixo Z"}, {"cut", "Corta no meio e coloca uns pinos de encaixe."}, {"slice", "Kör slicning nu"}, {"slice", "Slice nu"},
                                                                                        {"rotate", "Не могли бы вы повернуть фигурку на 90° вокруг оси Z?"}, {"arrange", "จัดเรียงทุกอย่างบนเพลทให้เรียบร้อย"}, {"remove", "这个小模型不要了，帮我去掉"},
                                                                                        {"orient", "Orientați modelul ca să fie nevoie de cât mai puțini suporți"}, {"orient", "Parçayı baskıya en uygun konuma getirin"}}) {
        INFO(type << ": " << order);
        CHECK(asks_for(type, order));
    }
    CHECK(asks_for("set", "不要支撑", {}, "enable_support"));
    CHECK(asks_for("set", "不要支撐", {}, "enable_support"));
    CHECK_FALSE(asks_for("set", "不要把填充改成30%", {}, "sparse_infill_density"));
    for (const char *order : {"Zet mijn naam Vincent op de voorkant", "Graveer 2026 in de onderkant", "Maak een naambordje met Emma", "Put the text Hello on top", "Write Emma on the front"}) CHECK(asks_for("text", order, {"Vincent", "2026", "Emma", "Hello"}));
    for (const char *order : {"Boor een gat van 5 mm in het midden", "Voeg een kubus van 20 mm toe", "Maak er een oogje aan", "Add a cylinder of 10 mm", "Drill a hole through the middle"}) CHECK(asks_for("shape", order));
    // What has to be written is enough to know that the order is about a text.
    for (const char *order : {"Zet Vincent op de voorkant", "Put Vincent on the front", "Setz Vincent auf die Vorderseite", "Mets Vincent sur le devant", "Vincentを上面に追加して"}) {
        INFO(order);
        CHECK(asks_for("text", order, {"Vincent"}));
        CHECK_FALSE(asks_for("text", order, {"Emma"}));
        CHECK_FALSE(asks_for("text", order, {"Vincent the great"}));
    }
    CHECK_FALSE(asks_for("text", "Zet Vincent niet op de voorkant", {"Vincent"}));
    CHECK_FALSE(asks_for("text", "Staat Vincent op de voorkant?", {"Vincent"}));
    CHECK(asks_for("text", "Zet 'Emma & Zoë 2026' op de voorkant", {"Emma & Zoë 2026"}));
    CHECK_FALSE(asks_for("text", "Zet Emmanuel op de voorkant", {"Emma"}));
    CHECK_FALSE(asks_for("text", "Make the lid bigger", {"Made by the best"})); // the words of a project do not count
    CHECK_FALSE(asks_for("text", "Make the lid bigger", {"Lid 2"}));
    CHECK_FALSE(asks_for("shape", "Gira la pieza del centro 45 grados"));
    CHECK_FALSE(asks_for("shape", "Mova a peça para fora"));
    for (const char *question : {"Welke tekst staat erop?", "Is het gat groot genoeg?", "Zet er geen tekst op", "Don't drill a hole", "Should I add a hole?"}) {
        INFO(question);
        CHECK_FALSE(asks_for("text", question, {"tekst", "hole", "gat"}));
        CHECK_FALSE(asks_for("shape", question));
    }
    CHECK_FALSE(asks_for("remove", "Please dont remove the lid"));
    CHECK_FALSE(asks_for("remove", "dont remove lid"));
    CHECK_FALSE(asks_for("remove", "Не могли бы вы не удалять основание?"));
    CHECK_FALSE(asks_for("remove", "No elimines la base del modelo"));
    CHECK_FALSE(asks_for("remove", "Não remova a base no meio"));
    // The name of a setting counts as well, also when it is inflected.
    CHECK(asks_for("set", "Schalte das Bügeln ein", {"bügeln"}, "ironing_type"));
    CHECK(asks_for("set", "Уменьши ширину каймы", {"ширина"}, "brim_width"));
    CHECK_FALSE(asks_for("set", "Schalte das Bügeln ein", {"naht"}, "seam_position"));
    CHECK_FALSE(asks_for("set", "Aktiviere die Stützen", {"aktivieren"}, "spiral_mode"));
    // Capitals and punctuation of every script.
    CHECK(plain_question("ÖFFNE Łódź ΆΝΟΙΞΕ УДАЛИ Ёлка。？") == "öffne łódź άνοιξε удали ёлка. ?");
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

TEST_CASE("Replies are normalized or refused", "[assistant]")
{
    Json raw     = Json::parse(good_reply);
    raw["extra"] = raw["actions"][0]["extra"] = 1;
    raw["actions"][0]["parts"] = {2, 1, 2};
    auto reply = normalize_assistant_reply(raw);
    CHECK(reply.error.empty());
    CHECK(reply.content == good_content);

    // Only a real true counts, and only together with an action.
    raw["direct"] = "true";
    CHECK(normalize_assistant_reply(raw).content["direct"] == false);
    raw.erase("direct");
    CHECK(normalize_assistant_reply(raw).content["direct"] == false);
    CHECK(normalize_assistant_reply({{"answer", "x"}, {"direct", true}, {"actions", Json::array()}}).content["direct"] == false);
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
    for (const char *key : {"type", "objects", "parts", "setting", "value", "x", "y", "z", "variant"}) {
        INFO(key);
        Json missing = Json::parse(good_reply);
        missing["actions"][0].erase(key);
        CHECK_FALSE(normalize_assistant_reply(missing).error.empty());
    }
    for (const char *bad : {"null", "[]", R"({"answer":"x"})"}) CHECK_FALSE(normalize_assistant_reply(Json::parse(bad)).error.empty());
}

TEST_CASE("Layer changes and comparisons need their own kind of order", "[assistant]")
{
    CHECK(asks_for("pause", "Pauzeer op laag 20"));
    CHECK(asks_for("pause", "Zet een pauze als 3 mm klaar is"));
    CHECK(asks_for("pause", "Haal de pauze weg"));
    CHECK_FALSE(asks_for("pause", "Wissel op 3 mm naar rood"));
    CHECK_FALSE(asks_for("pause", "Waarom stopt de printer?"));
    CHECK(asks_for("swap", "Wissel op 3 mm naar rood"));
    CHECK(asks_for("swap", "Verwijder de filamentwissel"));
    CHECK_FALSE(asks_for("swap", "Haal de pauze weg"));
    CHECK_FALSE(asks_for("remove", "Haal de pauze weg"));
    CHECK(asks_for("compare", "Wat is sneller: 0,16 of 0,24?"));
    CHECK(asks_for("compare", "Vergelijk 10% en 20% vulling"));
    CHECK_FALSE(asks_for("compare", "Zet de vulling op 20%"));
    CHECK(asks_for("profile", "Kies het profiel 0.16mm"));
    CHECK(asks_for("plate", "Open printbed 2"));
    CHECK_FALSE(asks_for("plate", "Wat staat er op printbed 2?"));
    CHECK_FALSE(asks_for("profile", "Haal de pauze weg"));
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
    CHECK(contains(args, AssistantProvider::contract));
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

TEST_CASE("The pieces of a drawing are checked one by one", "[AssistantProvider]")
{
    const Json petal = {{"shape", "outline"}, {"hole", false}, {"slot", 2}, {"size", {0, 0, 3}}, {"at", {0, 0, 0}}, {"turn", {0, 0, 0}}, {"taper", 0}, {"corner", 0}, {"round", 1.2}, {"count", 7}, {"points", {0, 0, 14, 5, 14, -5}}, {"smooth", true}, {"text", ""}};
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

    CHECK_FALSE(drawn(Json::array()).error.empty());
    CHECK_FALSE(drawn("box").error.empty());
    CHECK_FALSE(drawn(Json(std::vector<Json>(81, petal))).error.empty());
    CHECK_FALSE(drawn(Json(std::vector<Json>(6, with("count", 72)))).error.empty()); // more than 400 together
    for (const auto &wrong : {with("shape", "mesh"), with("hole", 1), with("slot", -1), with("count", 73), with("count", 1.5), with("size", {1, 2, 3, 4}), with("size", {1, "2", 3}), with("at", {0, 0, 5000}),
                              with("points", {1, 2, 3}), with("points", Json(std::vector<int>(402, 1))), with("points", {1, nullptr}), with("round", "big"), with("text", std::string(200, 'a')), Json("box")})
        CHECK_FALSE(drawn({petal, wrong}).error.empty());

    // Every other action goes without them.
    const Json other = {{"type", "arrange"}, {"objects", Json::array()}, {"parts", Json::array()}, {"setting", ""}, {"value", ""}, {"x", 0}, {"y", 0}, {"z", 0}, {"variant", 0}, {"pieces", Json::array()}};
    CHECK_FALSE(normalize_assistant_reply({{"answer", "x"}, {"direct", true}, {"actions", {other}}}).content["actions"][0].contains("pieces"));
}
