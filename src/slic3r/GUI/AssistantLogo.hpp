#ifndef slic3r_AssistantLogo_hpp_
#define slic3r_AssistantLogo_hpp_

#include "AssistantProvider.hpp"
#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/NSVGUtils.hpp"
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <limits>
#include <optional>
#include <string>
#include <vector>

// A logo that the user gives the assistant as an SVG file. The file stays in the app: the assistant only gets to see a
// picture of it, its proportions and its colours, and says where it goes.
namespace Slic3r { namespace GUI { namespace AssistantLogo {

struct Colour
{
    std::string code;  // such as #00AE42
    ExPolygons  shape; // what can be seen of it, so the colours never overlap
};

struct Logo
{
    std::string              name;
    std::vector<Colour>      colours; // the largest first
    std::vector<std::string> missing; // what the file has as well, but cannot be read
};

constexpr double width         = 100;     // in mm, of a logo that was read
constexpr size_t most_colours  = 8;
constexpr size_t largest_file  = 1000000; // in bytes
constexpr size_t most_shapes   = 2000;

enum class Problem { None, Empty, Heavy };

inline double area_of(const ExPolygons &shape)
{
    double total = 0;
    for (const auto &part : shape) total += part.area();
    return total;
}

// Without the elements of this name and everything in them: they say how something else is drawn, and the parser would
// draw them as well.
inline std::string without(std::string svg, const std::string &name)
{
    const std::string open = "<" + name, close = "</" + name;
    for (size_t at = svg.find(open); at != std::string::npos; at = svg.find(open, at)) {
        const char next = at + open.size() < svg.size() ? svg[at + open.size()] : ' ';
        if (std::isalnum((unsigned char) next) || next == '-') { at += open.size(); continue; } // another name that starts the same
        size_t end = svg.find('>', at);
        if (end == std::string::npos) break;
        if (svg[end - 1] != '/') {
            const size_t last = svg.find(close, end);
            end               = last == std::string::npos ? last : svg.find('>', last);
            if (end == std::string::npos) break;
        }
        svg.erase(at, end - at + 1);
    }
    return svg;
}

inline bool contains(const std::string &svg, const std::string &name)
{
    for (size_t at = svg.find("<" + name); at != std::string::npos; at = svg.find("<" + name, at + 1))
        if (const size_t next = at + 1 + name.size(); next < svg.size() && !std::isalnum((unsigned char) svg[next]) && svg[next] != '-') return true;
    return false;
}

// The colour of something that is drawn, 0xBBGGRR, or nothing if it cannot be seen. A gradient counts as its middle colour.
inline std::optional<unsigned> seen(const NSVGpaint &paint, float opacity)
{
    unsigned colour = 0;
    if (paint.type == NSVG_PAINT_COLOR) colour = paint.color;
    else if ((paint.type == NSVG_PAINT_LINEAR_GRADIENT || paint.type == NSVG_PAINT_RADIAL_GRADIENT) && paint.gradient && paint.gradient->nstops > 0)
        colour = paint.gradient->stops[paint.gradient->nstops / 2].color;
    else
        return {};
    if (float(colour >> 24) / 255 * opacity < 0.1f) return {};
    return colour & 0xFFFFFF;
}

inline int difference(unsigned a, unsigned b)
{
    int most = 0;
    for (int shift : {0, 8, 16}) most = std::max(most, std::abs(int(a >> shift & 0xFF) - int(b >> shift & 0xFF)));
    return most;
}

// name: what the user calls it, usually that of the file.
inline std::optional<Logo> read(const std::string &file, const std::string &name, Problem *problem = nullptr)
{
    auto fail = [problem](Problem why) { if (problem) *problem = why; return std::optional<Logo>(); };
    if (file.size() > largest_file) return fail(Problem::Heavy);
    std::string svg = file;
    for (const char *helper : {"mask", "pattern", "symbol", "marker"}) svg = without(svg, helper);
    const auto image = nsvgParse(prepare_svg(svg));
    if (!image || !image->shapes) return fail(Problem::Empty);

    float low = std::numeric_limits<float>::max(), high = std::numeric_limits<float>::lowest();
    for (const NSVGshape *shape = image->shapes; shape; shape = shape->next) {
        const float line = shape->stroke.type == NSVG_PAINT_NONE ? 0 : shape->strokeWidth / 2;
        low  = std::min(low, shape->bounds[0] - line);
        high = std::max(high, shape->bounds[2] + line);
    }
    if (!(high - low > 1e-3f) || !std::isfinite(high - low)) return fail(Problem::Empty);
    if (get_shapes_count(*image) > most_shapes) return fail(Problem::Heavy);

    const double   curve = 0.02 / SCALING_FACTOR; // how far a curve may be off
    NSVGLineParams params(curve * curve);
    params.scale = width / double(high - low) / SCALING_FACTOR;
    const auto clips = collect_clip_regions(*image, params);
    const auto drawn = create_shape_with_ids(*image, params, &clips);
    std::vector<const NSVGshape *> shapes;
    for (const NSVGshape *shape = image->shapes; shape; shape = shape->next) shapes.push_back(shape);

    // From the top down, because only what nothing lies on can be seen.
    struct Region { unsigned colour; ExPolygons shape; };
    std::vector<Region> regions;
    ExPolygons          covered;
    const auto          until = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    for (auto one = drawn.rbegin(); one != drawn.rend(); ++one) {
        if (std::chrono::steady_clock::now() > until) return fail(Problem::Heavy);
        if (one->id / 2 >= shapes.size()) continue;
        const NSVGshape &from   = *shapes[one->id / 2]; // see create_shape_with_ids()
        const auto       colour = seen(one->id % 2 ? from.stroke : from.fill, from.opacity);
        if (!colour) continue;
        ExPolygons visible = covered.empty() ? union_ex(one->expoly) : diff_ex(one->expoly, covered);
        if (visible.empty()) continue;
        covered = covered.empty() ? visible : union_ex(covered, visible);
        auto same = std::find_if(regions.begin(), regions.end(), [&colour](const Region &region) { return region.colour == *colour; });
        if (same == regions.end()) regions.push_back({*colour, std::move(visible)});
        else append(same->shape, std::move(visible));
    }

    // Shades that hardly differ are one colour, and the smallest ones go along with what they look like most.
    auto by_size = [&regions] { std::stable_sort(regions.begin(), regions.end(), [](const Region &a, const Region &b) { return area_of(a.shape) > area_of(b.shape); }); };
    by_size();
    while (regions.size() > 1) {
        bool joined = false;
        for (size_t i = regions.size(); i-- > 1 && !joined;) {
            const auto near = std::min_element(regions.begin(), regions.begin() + i, [&](const Region &a, const Region &b) { return difference(a.colour, regions[i].colour) < difference(b.colour, regions[i].colour); });
            if (difference(near->colour, regions[i].colour) > 24 && regions.size() <= most_colours) continue;
            append(near->shape, std::move(regions[i].shape));
            regions.erase(regions.begin() + i);
            joined = true;
        }
        if (!joined) break;
        by_size();
    }

    Logo logo;
    logo.name = name;
    for (auto &region : regions) {
        const float sliver = float(scale_(0.02)); // what stays behind along an edge
        ExPolygons  shape  = offset_ex(offset_ex(union_ex(region.shape), -sliver), sliver);
        shape.erase(std::remove_if(shape.begin(), shape.end(), [](const ExPolygon &part) { return part.area() < scale_(0.1) * scale_(0.1); }), shape.end());
        if (shape.empty()) continue;
        char code[8];
        std::snprintf(code, sizeof(code), "#%02X%02X%02X", region.colour & 0xFF, region.colour >> 8 & 0xFF, region.colour >> 16 & 0xFF);
        logo.colours.push_back({code, std::move(shape)});
    }
    if (logo.colours.empty()) return fail(Problem::Empty);
    for (const char *part : {"text", "image", "use"})
        if (contains(svg, part)) logo.missing.push_back(part);
    return logo;
}

// What the assistant gets to know.
inline nlohmann::json describe(const Logo &logo)
{
    ExPolygons all;
    for (const auto &colour : logo.colours) append(all, colour.shape);
    const Vec2d    size  = unscale(get_extents(all).size());
    const double   total = area_of(all);
    nlohmann::json colours = nlohmann::json::array();
    auto           percent = [](double share) { return int(std::lround(100 * share)); };
    for (const auto &colour : logo.colours) {
        const Vec2d own = unscale(get_extents(colour.shape).size());
        colours.push_back({{"colour", colour.code}, {"color_name", colour_name(colour.code)}, {"share_percent", percent(area_of(colour.shape) / total)},
                           {"size_percent", {percent(own.x() / size.x()), percent(own.y() / size.y())}}});
    }
    nlohmann::json row = {{"name", logo.name}, {"height_per_width", std::round(1000 * size.y() / size.x()) / 1000}, {"colours", colours}};
    if (!logo.missing.empty()) row["not_read"] = logo.missing;
    return row;
}

struct Part { int slot; ExPolygons shape; };

// The chosen colours, taken together by filament, with the middle of it all at the origin. slots: one per colour, and what is
// below 0 is left out.
inline std::vector<Part> chosen(const Logo &logo, const std::vector<int> &slots)
{
    std::vector<Part> parts;
    ExPolygons        all;
    for (size_t i = 0; i < logo.colours.size() && i < slots.size(); ++i) {
        if (slots[i] < 0) continue;
        append(all, logo.colours[i].shape);
        const auto same = std::find_if(parts.begin(), parts.end(), [&](const Part &part) { return part.slot == slots[i]; });
        if (same == parts.end()) parts.push_back({slots[i], logo.colours[i].shape});
        else append(same->shape, logo.colours[i].shape);
    }
    if (parts.empty()) return parts;
    const Point middle = get_extents(all).center();
    for (auto &part : parts) {
        part.shape = union_ex(part.shape);
        for (auto &piece : part.shape) piece.translate(-middle);
    }
    return parts;
}

inline double wide(const std::vector<Part> &parts)
{
    BoundingBox box;
    for (const auto &part : parts) box.merge(get_extents(part.shape));
    return unscale<double>(box.size().x());
}

inline ExPolygons scaled_to(ExPolygons shape, double by)
{
    for (auto &piece : shape) piece.scale(by);
    return union_ex(shape);
}

// How much of it is too thin to be printed.
inline double too_thin(const ExPolygons &shape, double line = 0.4)
{
    const float half = float(scale_(line / 2));
    const double all = area_of(shape);
    return all > 0 ? std::max(0., 1 - area_of(offset_ex(offset_ex(shape, -half), half)) / all) : 1.;
}

}}} // namespace Slic3r::GUI::AssistantLogo

#endif
