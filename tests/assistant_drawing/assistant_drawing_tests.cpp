#define CATCH_CONFIG_MAIN
#include <catch2/catch.hpp>

#include "slic3r/GUI/AssistantDrawing.hpp"

using namespace Slic3r;
using namespace Slic3r::GUI;
using Json = nlohmann::json;

// Pieces as the app passes them on: with every field.
static Json pieces(const char *text)
{
    Json rows = Json::parse(text);
    for (auto &row : rows) {
        Json full = {{"shape", ""}, {"text", ""}, {"part", ""}, {"hole", false}, {"smooth", false}, {"slot", 1}, {"count", 1}, {"size", {0, 0, 0}}, {"at", {0, 0, 0}},
                     {"turn", {0, 0, 0}}, {"taper", 0}, {"corner", 0}, {"round", 0}, {"points", Json::array()}};
        full.update(row);
        row = full;
    }
    return rows;
}

static double volume(const AssistantDrawing::Result &drawing, int slot)
{
    for (const auto &part : drawing.parts)
        if (part.slot() == slot) return its_volume(part.mesh.its);
    return 0;
}

static void check_clean(const AssistantDrawing::Result &drawing)
{
    CHECK(drawing.failed == 0);
    REQUIRE(!drawing.parts.empty());
    for (const auto &part : drawing.parts) CHECK(!part.mesh.stats().has_any_issue());
}

// The sides of the petals lie against each other.
static const char *const FLOWER = R"([
    {"shape": "outline", "points": [2, -1.14, 8.5, -4.86, 15, -8.57, 22.5, -11.72, 27.6, -5.12, 30, 0, 27.6, 5.12, 22.5, 11.72, 15, 8.57, 8.5, 4.86, 2, 1.14], "smooth": true, "size": [0, 0, 3], "round": 1, "count": 6},
    {"shape": "outline", "points": [4.609, 0.017, 8.64, 0.035, 12.671, 0.053, 18.6, 0.185, 18.713, 7.328, 18.706, 10.8, 15.703, 12.542, 9.46, 16.015, 6.381, 10.947, 4.35, 7.465, 2.319, 3.983], "smooth": true, "size": [0, 0, 4.2], "round": 1, "count": 6},
    {"shape": "cylinder", "size": [13, 13, 6.5], "round": 1.5},
    {"shape": "outline", "points": [-2.3, -26, -1, -45, -1.5, -60, -4, -78, 0, -79, 2.5, -60, 3, -45, 1.5, -26], "smooth": true, "size": [0, 0, 3.2], "round": 1},
    {"shape": "outline", "points": [0, -62, 8, -61, 18, -55, 25, -47, 14, -49, 5, -55], "smooth": true, "size": [0, 0, 2.6], "round": 0.8},
    {"shape": "outline", "points": [0, -56, -8, -55, -18, -49, -25, -41, -14, -43, -5, -49], "smooth": true, "size": [0, 0, 2.6], "round": 0.8},
    {"shape": "sphere", "size": [2, 2, 2], "at": [4, 0, 5.5], "count": 8},
    {"shape": "sphere", "size": [3.4, 3.4, 3], "at": [0, 0, 5.3]}])";

// Each vein is taken away from a petal, and after that more petals are added.
static const char *const VEINS = R"([
    {"shape": "outline", "points": [4, -2.5, 14, -6, 24, -8.5, 31, -6, 34, 0, 31, 6, 24, 8.5, 14, 6, 4, 2.5], "smooth": true, "size": [0, 0, 3], "round": 1.2, "count": 8},
    {"shape": "box", "size": [12, 1, 2], "at": [23, 0, 2.2], "corner": 0.4, "count": 8, "hole": true},
    {"shape": "outline", "points": [4.46, -0.32, 10.85, -0.05, 16.89, 1.04, 20.86, 4.53, 21.25, 8.8, 17.95, 11.55, 12.68, 11.2, 7.63, 7.71, 2.93, 3.38], "smooth": true, "size": [0, 0, 5], "round": 1.2, "count": 8},
    {"shape": "cylinder", "size": [16, 16, 7], "round": 2},
    {"shape": "sphere", "size": [2.4, 2.4, 2.4], "at": [5, 0, 5.8], "count": 12},
    {"shape": "sphere", "size": [2.4, 2.4, 2.4], "at": [2.6, 0, 5.8], "count": 6},
    {"shape": "sphere", "size": [2.4, 2.4, 2.4], "at": [0, 0, 5.8]}])";

// The rounded top of the narrow petals crosses itself.
static const char *const NARROW_PETALS = R"([
    {"shape": "outline", "points": [2, -1.143, 8.5, -4.858, 15, -8.574, 22.5, -10.178, 27.6, -5.332, 30, 0, 27.6, 5.332, 22.5, 10.178, 15, 8.574, 8.5, 4.858, 2, 1.143], "smooth": true, "size": [0, 0, 3], "round": 1.2, "count": 6},
    {"shape": "outline", "points": [0.0, 0.0, 6.313, 0.065, 12.676, 0.044, 17.38, 2.298, 18.534, 7.698, 18.706, 10.8, 15.934, 12.202, 10.68, 13.902, 6.376, 10.956, 3.213, 5.435, 0.0, 0.0], "smooth": true, "size": [0, 0, 4.2], "round": 1, "count": 6},
    {"shape": "cylinder", "size": [13, 13, 6.5], "round": 1},
    {"shape": "outline", "points": [-2.3, -26, -1, -45, -1.5, -60, -4, -78, 0, -79, 2.5, -60, 3, -45, 1.5, -26], "smooth": true, "size": [0, 0, 3.2], "round": 1},
    {"shape": "outline", "points": [0, -62, 8, -61, 18, -55, 25, -47, 14, -49, 5, -55], "smooth": true, "size": [0, 0, 2.6], "round": 0.8},
    {"shape": "outline", "points": [0, -56, -8, -55, -18, -49, -25, -41, -14, -43, -5, -49], "smooth": true, "size": [0, 0, 2.6], "round": 0.8},
    {"shape": "sphere", "size": [2, 2, 2], "at": [4, 0, 5.5], "count": 8},
    {"shape": "sphere", "size": [3.4, 3.4, 3], "at": [0, 0, 5.3]}])";

// Halfway there is a surface that crosses itself.
static const char *const BLOCKS = R"([
    {"shape": "box", "at": [2, 3, 0], "size": [4, 3, 4], "turn": [0, 0, 45], "round": 0.5, "count": 3},
    {"shape": "box", "at": [3, -3, 0], "size": [2, 7, 2], "turn": [0, 0, 0], "round": 0.5},
    {"shape": "sphere", "at": [5, -4, 0], "size": [5, 4, 4], "turn": [0, 0, 0]},
    {"shape": "cylinder", "at": [4, 4, 0], "size": [2, 5, 1], "turn": [0, 0, 90], "count": 4, "hole": true},
    {"shape": "turned", "at": [-1, -4, 1], "size": [0, 0, 0], "turn": [0, 0, 0], "points": [0, 0, 5, 0, 6, 3, 3, 6, 0, 6], "count": 3},
    {"shape": "box", "at": [-3, -3, 0], "size": [6, 6, 4], "turn": [0, 0, 0]},
    {"shape": "turned", "at": [3, 0, 0], "size": [0, 0, 0], "turn": [0, 0, 0], "points": [0, 0, 5, 0, 6, 3, 3, 6, 0, 6], "hole": true, "slot": 2},
    {"shape": "ring", "at": [0, 4, 2], "size": [20, 4, 4], "turn": [0, 0, 30]},
    {"shape": "turned", "at": [-1, 4, 0], "size": [0, 0, 0], "turn": [0, 0, 0], "points": [0, 0, 5, 0, 6, 3, 3, 6, 0, 6], "slot": 2},
    {"shape": "cylinder", "at": [2, 3, 1], "size": [2, 3, 2], "turn": [0, 0, 0]},
    {"shape": "turned", "at": [5, 6, 1], "size": [0, 0, 0], "turn": [0, 0, 0], "points": [0, 0, 5, 0, 6, 3, 3, 6, 0, 6]},
    {"shape": "sphere", "at": [2, -5, 0], "size": [2, 7, 3], "turn": [0, 0, 45], "slot": 2},
    {"shape": "box", "at": [0, -3, 0], "size": [3, 5, 4], "turn": [0, 0, 30], "round": 0.5, "hole": true},
    {"shape": "box", "at": [1, -6, 0], "size": [2, 2, 4], "turn": [0, 0, 0], "round": 0.5},
    {"shape": "ring", "at": [-1, -3, 0], "size": [20, 4, 4], "turn": [0, 0, 0], "hole": true}])";

// Shapes that share a side. At a slant the library counts material double here.
static const char *const SHARED_SIDES = R"([
    {"shape": "box", "at": [3, 3, 0], "size": [3, 2, 1], "turn": [0, 0, 0]},
    {"shape": "box", "at": [-6, -4, 2], "size": [5, 6, 1], "turn": [0, 0, 45]},
    {"shape": "box", "at": [1, 1, 0], "size": [8, 2, 4], "turn": [0, 0, 0]},
    {"shape": "cylinder", "at": [-4, -5, 2], "size": [6, 2, 3], "turn": [0, 0, 45], "count": 4},
    {"shape": "box", "at": [3, -3, 2], "size": [6, 2, 3], "turn": [0, 0, 0], "count": 3, "slot": 2},
    {"shape": "ring", "at": [-5, 5, 0], "size": [20, 4, 4], "turn": [0, 0, 0]},
    {"shape": "box", "at": [-3, 6, 0], "size": [6, 2, 1], "turn": [0, 0, 45], "count": 6},
    {"shape": "cylinder", "at": [5, 4, 1], "size": [7, 3, 4], "turn": [0, 0, 30], "count": 2, "hole": true, "slot": 2},
    {"shape": "box", "at": [0, -1, 0], "size": [6, 2, 4], "turn": [0, 0, 0], "round": 0.5, "slot": 2},
    {"shape": "box", "at": [3, -1, 1], "size": [5, 2, 4], "turn": [0, 0, 0]}])";

TEST_CASE("Petals that touch become one closed model", "[AssistantDrawing]")
{
    const auto drawing = AssistantDrawing::build(pieces(FLOWER));
    check_clean(drawing);
    CHECK(volume(drawing, 1) == Approx(10402.9).epsilon(0.002));
}

TEST_CASE("Petals with veins become one closed model", "[AssistantDrawing]")
{
    const auto drawing = AssistantDrawing::build(pieces(VEINS));
    check_clean(drawing);
    CHECK(volume(drawing, 1) == Approx(11519.9).epsilon(0.002));
}

TEST_CASE("Parts with a name are each one closed model", "[AssistantDrawing]")
{
    Json rows = pieces(VEINS);
    for (size_t i = 0; i < rows.size(); ++i) rows[i]["part"] = i < 2 ? "outer petals" : i < 3 ? "inner petals" : "heart";
    const auto drawing = AssistantDrawing::build(rows);
    check_clean(drawing);
    CHECK(drawing.parts.size() == 3);
}

TEST_CASE("A small hole in a large piece stays", "[AssistantDrawing]")
{
    // What the hole takes away is less than the rounding in a volume that is added up in float.
    for (const char *text : {R"([
            {"shape": "cylinder", "size": [200, 200, 80], "round": 5},
            {"shape": "box", "size": [1, 1, 2.2], "at": [60.03, 61.44, 79.8], "hole": true},
            {"shape": "sphere", "size": [4, 4, 4], "at": [0, 0, 78]}])", R"([
            {"shape": "box", "size": [250, 250, 5], "corner": 10, "round": 2},
            {"shape": "box", "size": [0.6, 0.6, 2.2], "at": [-25.4, 32.07, 4.8], "hole": true},
            {"shape": "sphere", "size": [4, 4, 4], "at": [0, 0, 3]}])"}) {
        Json       rows = pieces(text);
        const auto with = AssistantDrawing::build(rows);
        rows.erase(1);
        const auto without = AssistantDrawing::build(rows);
        check_clean(with);
        check_clean(without);
        CHECK(with.parts[0].mesh.facets_count() > without.parts[0].mesh.facets_count());
    }
}

// The flat top of the mug is one fan of triangles up to the axis, and the hole has the same axis.
TEST_CASE("The inside of a mug is taken out of a solid turned shape", "[AssistantDrawing]")
{
    const auto drawing = AssistantDrawing::build(pieces(R"([
        {"shape": "turned", "part": "Mug", "points": [0, 0, 34, 0, 34, 84, 39, 89, 39, 94, 38.7, 94.7, 38, 95, 0, 95]},
        {"shape": "turned", "hole": true, "points": [0, 4, 29.5, 4, 31, 5.5, 31, 94, 31.3, 94.7, 32, 95, 32, 97, 0, 97]}])"));
    check_clean(drawing);
    CHECK(volume(drawing, 1) == Approx(79986).epsilon(0.01)); // solid it is 354505
}

TEST_CASE("A part that was drawn over another one is not inside it", "[AssistantDrawing]")
{
    // The flower comes after the stem because of its heart, so without this it would win where they overlap.
    const auto drawing = AssistantDrawing::build(pieces(R"([
        {"shape": "cylinder", "size": [40, 40, 4], "part": "flower"},
        {"shape": "box", "size": [6, 60, 3], "at": [0, -35, 2], "part": "stem"},
        {"shape": "cylinder", "size": [8, 8, 8], "part": "flower"}])"));
    check_clean(drawing);
    REQUIRE(drawing.parts.size() == 2);
    double apart = 0;
    for (const auto &part : drawing.parts) apart += AssistantDrawing::volume_of(part.mesh);
    CHECK(drawing.parts[0].key.first == "stem");
    CHECK(AssistantDrawing::volume_of(drawing.parts[0].mesh) == Approx(6 * 60 * 3).epsilon(0.001));
    const auto whole = AssistantDrawing::combine({&drawing.parts[0].mesh, &drawing.parts[1].mesh}, {}, "UNION");
    REQUIRE(whole);
    CHECK(apart == Approx(AssistantDrawing::volume_of(*whole)).epsilon(0.001));
}

TEST_CASE("The fast way can deal with petals that touch", "[AssistantDrawing]")
{
    const AssistantDrawing::Piece petal(pieces(FLOWER)[0]);
    std::vector<TriangleMesh>     petals;
    for (int i = 0; i < petal.count; ++i)
        for (auto mesh : AssistantDrawing::make(petal)) {
            its_transform(mesh, Transform3d(Eigen::AngleAxisd(2 * PI * i / petal.count, Vec3d::UnitZ())));
            petals.emplace_back(std::move(mesh));
        }
    const auto exact = AssistantDrawing::combine(AssistantDrawing::pointers(petals), {}, "UNION", AssistantDrawing::Way::Exact, std::chrono::steady_clock::now() + std::chrono::minutes(2));
    const auto slant = AssistantDrawing::combine(AssistantDrawing::pointers(petals), {}, "UNION", AssistantDrawing::Way::Slant);
    REQUIRE(slant);
    CHECK(AssistantDrawing::without_errors(*slant));
    if (exact) CHECK(its_volume(slant->its) == Approx(its_volume(exact->its)).epsilon(0.001));
}

TEST_CASE("An outline that crosses itself when it gets smaller does not end the app", "[AssistantDrawing]")
{
    check_clean(AssistantDrawing::build(pieces(NARROW_PETALS)));
}

TEST_CASE("The slow way does not end the app", "[AssistantDrawing]")
{
    const auto drawing = AssistantDrawing::build(pieces(BLOCKS));
    CHECK(drawing.failed == 0);
    CHECK(volume(drawing, 1) == Approx(1196.5).epsilon(0.002));
    CHECK(volume(drawing, 2) == Approx(337.6).epsilon(0.002));
}

TEST_CASE("Shapes that share a side are not counted double", "[AssistantDrawing]")
{
    const auto drawing = AssistantDrawing::build(pieces(SHARED_SIDES));
    check_clean(drawing);
    CHECK(volume(drawing, 1) == Approx(742.2).epsilon(0.002));
    CHECK(volume(drawing, 2) == Approx(139.5).epsilon(0.002));
}

// The library kept calculating forever when these parts were joined only to count them.
TEST_CASE("Counting loose pieces does not stop the app", "[AssistantDrawing]")
{
    const auto drawing = AssistantDrawing::build(pieces(R"([
        {"at": [1, 20, 0], "part": "A", "shape": "cylinder", "size": [5, 0, 2]},
        {"at": [-3, -20, 0], "part": "B", "points": [0, -10, 8, -4, 14, 4, 10, 11, 3, 12, 0, 8, -3, 12, -10, 11, -14, 4, -8, -4], "shape": "outline", "size": [0, 0, 4]},
        {"at": [-3, 0, 2], "hole": true, "shape": "cylinder", "size": [20, 0, 2]},
        {"at": [4, 5, 0], "count": 8, "part": "B", "points": [0, 0, 8, 0, 8, 4, 3, 6, 3, 12, 0, 12], "shape": "turned"},
        {"at": [-15, 3, 1], "count": 7, "hole": true, "round": 1, "shape": "cylinder", "size": [12, 0, 5]}])"));
    CHECK(drawing.failed == 0);
    CHECK(drawing.parts.size() == 2);
}

TEST_CASE("Loose pieces are counted over all parts", "[AssistantDrawing]")
{
    auto loose = [](const char *text) { return AssistantDrawing::build(pieces(text)).loose; };
    CHECK(loose(R"([{"shape": "box", "size": [10, 10, 2]}])") == 1);
    CHECK(loose(R"([{"shape": "box", "size": [10, 10, 2]}, {"shape": "box", "size": [10, 10, 2], "at": [20, 0, 0]}])") == 2);
    // On top of each other, next to each other, one inside the other, and apart.
    CHECK(loose(R"([{"shape": "box", "size": [10, 10, 2], "part": "a"}, {"shape": "box", "size": [4, 4, 2], "at": [0, 0, 2], "part": "b"}])") == 1);
    CHECK(loose(R"([{"shape": "box", "size": [10, 10, 2], "part": "a"}, {"shape": "box", "size": [10, 10, 2], "at": [10, 0, 0], "part": "b"}])") == 1);
    CHECK(loose(R"([{"shape": "box", "size": [10, 10, 4], "part": "a"}, {"shape": "cylinder", "size": [4, 4, 4], "part": "b"}])") == 1);
    CHECK(loose(R"([{"shape": "box", "size": [10, 10, 2], "part": "a"}, {"shape": "box", "size": [10, 10, 2], "at": [10.5, 0, 0], "part": "b"}])") == 2);
    // A small foot under a large plate, and only an edge in common.
    CHECK(loose(R"([{"shape": "cylinder", "size": [1, 1, 2], "at": [60, 60, 0], "part": "a"}, {"shape": "box", "size": [150, 150, 2], "at": [0, 0, 2], "part": "b"}])") == 1);
    CHECK(loose(R"([{"shape": "box", "size": [10, 10, 2], "part": "a"}, {"shape": "box", "size": [10, 10, 2], "at": [10, 10, 0], "part": "b"}])") == 2);
}

// The library sometimes left out the inside of the last piece, closed and without an error.
TEST_CASE("No piece disappears when they are joined", "[AssistantDrawing]")
{
    const Json rows = pieces(R"([
        {"at": [-2, 3, 0], "shape": "box", "size": [30, 4, 5]},
        {"at": [4, 15, 0], "round": 0.5, "shape": "cylinder", "size": [20, 0, 5], "turn": [45, 90, 90]},
        {"at": [3, 20, 0], "corner": 2, "shape": "box", "size": [20, 30, 4], "turn": [45, 0, 30]},
        {"at": [10, 10, 2], "hole": true, "shape": "cylinder", "size": [30, 0, 4], "taper": 100},
        {"at": [-4, 20, 0], "points": [0, 0, 8, 0, 8, 4, 3, 6, 3, 12, 0, 12], "shape": "turned"}])");
    for (int i = 0; i < 6; ++i) { // it depends on how the threads happen to run
        const auto drawing = AssistantDrawing::build(rows);
        CHECK(drawing.failed == 0);
        CHECK(volume(drawing, 1) == Approx(5048).margin(30));
    }
}

TEST_CASE("A result is only right with the hole in it and all of the rest", "[AssistantDrawing]")
{
    auto make = [](const char *text) { return TriangleMesh(AssistantDrawing::make(AssistantDrawing::Piece(pieces(text)[0])).front()); };
    const TriangleMesh plate = make(R"([{"shape": "box", "size": [60, 60, 3]}])");
    for (const char *height : {"5", "8", "12", "20", "30", "300"}) {
        INFO(height);
        const TriangleMesh drill = make((std::string(R"([{"shape": "cylinder", "at": [3, 2, -1], "size": [5, 5, )") + height + "]}]").c_str());
        CHECK_FALSE(AssistantDrawing::is_right(plate, {&plate}, {&drill})); // not cut at all
        const auto cut = AssistantDrawing::combine({&plate}, {&drill}, "A_NOT_B");
        REQUIRE(cut);
        CHECK(AssistantDrawing::is_right(*cut, {&plate}, {&drill}));
    }
    const TriangleMesh half = make(R"([{"shape": "box", "size": [30, 60, 3], "at": [15, 0, 0]}])");
    CHECK_FALSE(AssistantDrawing::is_right(half, {&plate}, {})); // too much is gone
    // Straight through a box with thin walls.
    const auto tube = AssistantDrawing::build(pieces(R"([{"shape": "box", "size": [60, 60, 60]}, {"shape": "box", "size": [56, 56, 56], "at": [0, 0, 2], "hole": true}])"));
    REQUIRE(tube.parts.size() == 1);
    const TriangleMesh across = make(R"([{"shape": "cylinder", "at": [0, 0, -10], "size": [10, 10, 80], "turn": [0, 90, 0]}])");
    CHECK_FALSE(AssistantDrawing::is_right(tube.parts[0].mesh, {&tube.parts[0].mesh}, {&across}));
    // Everything or nothing.
    const TriangleMesh all = make(R"([{"shape": "box", "size": [80, 80, 9], "at": [0, 0, -3]}])");
    CHECK(AssistantDrawing::is_right(TriangleMesh(), {&plate}, {&all}));
    CHECK_FALSE(AssistantDrawing::is_right(TriangleMesh(), {&plate}, {}));
}
