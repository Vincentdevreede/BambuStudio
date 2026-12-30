#define CATCH_CONFIG_MAIN
#include <catch2/catch.hpp>
#include "slic3r/GUI/BambuConnectLink.hpp"

using namespace Slic3r::GUI;

TEST_CASE("The link for Bambu Connect keeps the path and name whole", "[bambu_print]")
{
    CHECK(bambu_connect_link("/tmp/cube.gcode.3mf", "Cube") ==
          "bambu-connect://import-file?path=%2Ftmp%2Fcube.gcode.3mf&name=Cube&version=v1.0.0");
    CHECK(bambu_connect_link("C:\\My files\\a&b=c#1.gcode.3mf", "a&b=c#1") ==
          "bambu-connect://import-file?path=C%3A%5CMy%20files%5Ca%26b%3Dc%231.gcode.3mf&name=a%26b%3Dc%231&version=v1.0.0");
    CHECK(bambu_connect_link("/\xC3\xA9%20", "+") == "bambu-connect://import-file?path=%2F%C3%A9%2520&name=%2B&version=v1.0.0");
}

TEST_CASE("The program is taken from a registry command", "[bambu_print]")
{
    CHECK(program_of_command(L"\"C:\\Program Files\\Bambu Studio\\bambu-studio.exe\"  \"%1\"") == L"C:\\Program Files\\Bambu Studio\\bambu-studio.exe");
    CHECK(program_of_command(L"C:\\Program Files\\App\\app.exe %1") == L"C:\\Program Files\\App\\app.exe");
    CHECK(program_of_command(L"C:\\My apps\\APP.EXE %1") == L"C:\\My apps\\APP.EXE");
    CHECK(program_of_command(L" C:\\app %1") == L"C:\\app");
    CHECK(program_of_command(L"C:\\app") == L"C:\\app");
    CHECK(program_of_command(L"\"C:\\broken") == L"");
    CHECK(program_of_command(L"") == L"");
}
