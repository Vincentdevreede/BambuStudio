#define CATCH_CONFIG_MAIN
#include <catch2/catch.hpp>

#include "slic3r/GUI/AssistantLogo.hpp"

using namespace Slic3r;
using namespace Slic3r::GUI;

static std::string svg(const std::string &body) { return "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 200 100\">" + body + "</svg>"; }
static double      mm2(const ExPolygons &shape) { return AssistantLogo::area_of(shape) * SCALING_FACTOR * SCALING_FACTOR; }

// A blue sign of 200 x 100 with a white square of 40 x 40 on it.
static const std::string SIGN = svg(R"(<rect width="200" height="100" fill="#0044aa"/><rect x="80" y="30" width="40" height="40" fill="#fff"/>)");

TEST_CASE("The colours of a logo do not overlap", "[logo]")
{
    const auto logo = AssistantLogo::read(SIGN, "Sign");
    REQUIRE(logo);
    REQUIRE(logo->colours.size() == 2);
    CHECK(logo->colours[0].code == "#0044AA");
    CHECK(logo->colours[1].code == "#FFFFFF");
    // 100 mm wide, so 50 high, and the square is 20 x 20.
    CHECK(mm2(logo->colours[0].shape) == Approx(5000 - 400).epsilon(0.001));
    CHECK(mm2(logo->colours[1].shape) == Approx(400).epsilon(0.001));
    CHECK(intersection_ex(logo->colours[0].shape, logo->colours[1].shape).empty());
    CHECK(logo->missing.empty());
}

TEST_CASE("The assistant gets colours and proportions of a logo, and no shapes", "[logo]")
{
    const auto row = AssistantLogo::describe(*AssistantLogo::read(SIGN, "Sign"));
    CHECK(row["name"] == "Sign");
    CHECK(row["height_per_width"] == 0.5);
    REQUIRE(row["colours"].size() == 2);
    CHECK(row["colours"][0] == nlohmann::json({{"colour", "#0044AA"}, {"color_name", "blue"}, {"share_percent", 92}, {"size_percent", {100, 100}}}));
    CHECK(row["colours"][1]["size_percent"] == nlohmann::json({20, 40}));
    CHECK(!row.contains("not_read"));
    CHECK(row.size() == 3);
}

TEST_CASE("A logo is upright and not mirrored", "[logo]")
{
    // A small square at the top left.
    const auto logo = AssistantLogo::read(svg(R"(<rect width="200" height="100" fill="red"/><rect x="10" y="10" width="20" height="20" fill="black"/>)"), "");
    REQUIRE(logo);
    REQUIRE(logo->colours.size() == 2);
    const auto  parts  = AssistantLogo::chosen(*logo, {1, 2});
    REQUIRE(parts.size() == 2);
    const Vec2d square = unscale(get_extents(parts[1].shape).center());
    CHECK(square.x() == Approx(-40).margin(0.05));
    CHECK(square.y() == Approx(15).margin(0.05));
}

TEST_CASE("Colours can be left out or taken together", "[logo]")
{
    const auto logo = *AssistantLogo::read(SIGN, "Sign");
    const auto both = AssistantLogo::chosen(logo, {3, 3});
    REQUIRE(both.size() == 1);
    CHECK(both[0].slot == 3);
    CHECK(mm2(both[0].shape) == Approx(5000).epsilon(0.001));
    CHECK(AssistantLogo::wide(both) == Approx(100).epsilon(0.001));

    const auto square = AssistantLogo::chosen(logo, {-1, 2});
    REQUIRE(square.size() == 1);
    CHECK(AssistantLogo::wide(square) == Approx(20).epsilon(0.001));
    CHECK(get_extents(square[0].shape).center().cast<double>().norm() < scale_(0.01));
    CHECK(mm2(AssistantLogo::scaled_to(square[0].shape, 0.5)) == Approx(100).epsilon(0.001));
    CHECK(AssistantLogo::chosen(logo, {-1, -1}).empty());
}

TEST_CASE("Lines, gradients, styles and holes of a logo are read", "[logo]")
{
    SECTION("a line stays a line and is not filled in")
    {
        const auto logo = AssistantLogo::read(svg(R"(<circle cx="50" cy="50" r="45" fill="none" stroke="#111" stroke-width="10"/>)"), "");
        REQUIRE(logo);
        REQUIRE(logo->colours.size() == 1);
        CHECK(mm2(logo->colours[0].shape) == Approx(PI * (50 * 50 - 40 * 40)).epsilon(0.005));
    }
    SECTION("a hole")
    {
        const auto logo = AssistantLogo::read(svg(R"(<path fill-rule="evenodd" d="M0 0H100V100H0Z M25 25H75V75H25Z"/>)"), "");
        REQUIRE(logo);
        CHECK(mm2(logo->colours[0].shape) == Approx(7500).epsilon(0.001));
    }
    SECTION("a gradient counts as one colour")
    {
        const auto logo = AssistantLogo::read(svg(R"x(<defs><linearGradient id="g"><stop offset="0" stop-color="#ff0000"/><stop offset="1" stop-color="#ee0000"/></linearGradient></defs><rect width="100" height="100" fill="url(#g)"/>)x"), "");
        REQUIRE(logo);
        REQUIRE(logo->colours.size() == 1);
        CHECK(logo->colours[0].code == "#EE0000");
    }
    SECTION("colours in a style block")
    {
        const auto logo = AssistantLogo::read(svg(R"(<style>.a{fill:#00ae42}</style><rect class="a" width="100" height="100"/>)"), "");
        REQUIRE(logo);
        CHECK(logo->colours[0].code == "#00AE42");
    }
    SECTION("a mask is no part of the drawing")
    {
        const auto logo = AssistantLogo::read(svg(R"x(<mask id="m"><rect width="200" height="100" fill="white"/></mask><g mask="url(#m)"><rect width="50" height="50" fill="red"/></g>)x"), "");
        REQUIRE(logo);
        REQUIRE(logo->colours.size() == 1);
        CHECK(logo->colours[0].code == "#FF0000");
    }
    SECTION("what cannot be seen does not count")
    {
        const auto logo = AssistantLogo::read(svg(R"(<rect width="50" height="50" fill="red"/><rect width="50" height="50" fill="blue" fill-opacity="0"/>)"), "");
        REQUIRE(logo);
        REQUIRE(logo->colours.size() == 1);
        CHECK(logo->colours[0].code == "#FF0000");
    }
}

TEST_CASE("Almost the same colours are one, and there are never too many", "[logo]")
{
    const auto shades = AssistantLogo::read(svg(R"(<rect width="100" height="50" fill="#102030"/><rect x="100" width="50" height="50" fill="#122233"/>)"), "");
    REQUIRE(shades);
    REQUIRE(shades->colours.size() == 1);
    CHECK(shades->colours[0].code == "#102030");

    std::string body;
    for (int i = 0; i < 20; ++i) body += "<rect x=\"" + std::to_string(i * 10) + "\" width=\"10\" height=\"" + std::to_string(40 + i) + "\" fill=\"rgb(" + std::to_string(i * 12) + "," + std::to_string(240 - i * 12) + "," + std::to_string(i % 2 * 200) + ")\"/>";
    const auto many = AssistantLogo::read(svg(body), "");
    REQUIRE(many);
    CHECK(many->colours.size() <= AssistantLogo::most_colours);
    double total = 0;
    for (const auto &colour : many->colours) total += mm2(colour.shape);
    CHECK(total == Approx((20 * 40 + 190) * 10 / 4.).epsilon(0.005)); // nothing gets lost
}

TEST_CASE("The user hears what of a logo cannot be read", "[logo]")
{
    using AssistantLogo::Problem;
    const auto logo = AssistantLogo::read(svg(R"(<rect width="100" height="100"/><text x="5" y="5">Name</text>)"), "");
    REQUIRE(logo);
    CHECK(logo->missing == std::vector<std::string>{"text"});
    CHECK(AssistantLogo::describe(*logo)["not_read"] == nlohmann::json({"text"}));

    for (const std::string &file : {std::string(), std::string("no svg at all"), std::string("<svg>"), svg(""), svg("<text>Name</text>"), svg(R"(<rect width="100" height="100" fill="none"/>)"), svg("<mask id='x'><rect width='5' height='5'/>")}) {
        Problem problem = Problem::None;
        CAPTURE(file);
        const auto none = AssistantLogo::read(file, "", &problem);
        if (!none) CHECK(problem == Problem::Empty);
        if (file.find("<mask") == std::string::npos) CHECK(!none);
    }
    Problem problem = Problem::None;
    CHECK(!AssistantLogo::read(std::string(AssistantLogo::largest_file + 1, ' '), "", &problem));
    CHECK(problem == Problem::Heavy);
    std::string body;
    for (size_t i = 0; i <= AssistantLogo::most_shapes; ++i) body += "<rect x=\"" + std::to_string(i) + "\" width=\"1\" height=\"9\"/>";
    CHECK(!AssistantLogo::read(svg(body), "", &problem));
    CHECK(problem == Problem::Heavy);
}

TEST_CASE("Details that are too thin to print are noticed", "[logo]")
{
    const auto logo = *AssistantLogo::read(svg(R"(<rect width="100" height="50"/><rect y="60" width="100" height="1"/>)"), "");
    const auto part = AssistantLogo::chosen(logo, {0});
    REQUIRE(part.size() == 1);
    CHECK(AssistantLogo::too_thin(part[0].shape) < 0.01);                               // 100 mm wide: the line is 1 mm
    CHECK(AssistantLogo::too_thin(AssistantLogo::scaled_to(part[0].shape, 0.3)) > 0.01); // 30 mm wide: 0.3 mm
    CHECK(AssistantLogo::too_thin({}) == 1);
}
