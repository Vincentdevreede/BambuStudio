#ifndef slic3r_AssistantShapes_hpp_
#define slic3r_AssistantShapes_hpp_

#include "libslic3r/AABBMesh.hpp"
#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/Emboss.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "libslic3r/Utils.hpp"
#include <boost/nowide/fstream.hpp>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// Text and simple shapes that the assistant adds to a project, with the fonts that come with the app, so that a
// text looks the same on every computer.
namespace Slic3r { namespace GUI { namespace AssistantShapes {

inline indexed_triangle_set prism(const ExPolygons &outline, double height)
{
    indexed_triangle_set shape = Emboss::polygons2model(outline, Emboss::ProjectZ(height));
    if (its_volume(shape) < 0) its_flip_triangles(shape);
    return shape;
}

// In mm, around the origin.
inline Polygon circle(double diameter, int corners = 96)
{
    Polygon polygon;
    for (int i = 0; i < corners; ++i) polygon.points.emplace_back(Point::new_scale(diameter / 2 * std::cos(2 * PI * i / corners), diameter / 2 * std::sin(2 * PI * i / corners)));
    return polygon;
}

// A flat outline becomes a body that stands on z = 0.
inline TriangleMesh body(const ExPolygons &outline, double height)
{
    TriangleMesh mesh(prism(outline, height / SCALING_FACTOR));
    mesh.transform(Transform3d(Eigen::Scaling(SCALING_FACTOR)));
    return mesh;
}

inline std::vector<Emboss::FontFileWithCache> &text_fonts()
{
    static std::vector<Emboss::FontFileWithCache> fonts = [] {
        std::vector<Emboss::FontFileWithCache> found;
        for (const char *name : {"HarmonyOS_Sans_SC_Bold.ttf", "NanumGothic-Bold.ttf", "SourceHanSansJP-Bold.otf", "NotoSansThai-Bold.ttf", "Symbola.ttf"}) {
            boost::nowide::ifstream file(resources_dir() + "/fonts/" + name, std::ios::binary);
            auto data = std::make_unique<std::vector<unsigned char>>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
            if (data->empty()) continue;
            if (auto font = Emboss::create_font_file(std::move(data))) found.emplace_back(std::move(font));
        }
        return found;
    }();
    return fonts;
}
// In the units of the font. Empty if the font misses a character.
inline ExPolygons text_shapes(Emboss::FontFileWithCache &font, const std::string &text, const FontProp &style)
{
    bool unknown = false;
    Emboss::create_range_text(text, *font.font_file, style.collection_number.value_or(0), &unknown);
    if (unknown) return {};
    EmbossShape shape;
    return Emboss::text2shapes(shape, font, text.c_str(), style, 1.).expolygons;
}

// The outline of one line of text. Capitals are letter mm high, and the middle of the text is the origin. Empty if
// no font has all characters.
inline ExPolygons text_outline(const std::string &text, double letter)
{
    for (auto &font : text_fonts()) {
        const FontProp style;
        ExPolygons     outline = text_shapes(font, text, style), height = text_shapes(font, "H", style);
        if (height.empty()) height = text_shapes(font, "\xE0\xB8\x81", style); // the Thai font has no H
        if (outline.empty() || height.empty()) continue;
        const Point middle = get_extents(outline).center();
        const double scale = scale_(letter) / double(get_extents(height).size().y());
        for (auto &part : outline) {
            part.translate(-middle);
            part.scale(scale);
        }
        return union_ex(outline);
    }
    return {};
}

// A side of an object as someone in front of it sees it. In the coordinates of the bed.
struct Side
{
    Vec3d  right, up, out;
    Vec3d  origin;            // the middle of the side of the bounding box
    double width = 0, height = 0, through = 0;

    Side(const std::string &name, const BoundingBoxf3 &box)
    {
        const Vec3d x = Vec3d::UnitX(), y = Vec3d::UnitY(), z = Vec3d::UnitZ();
        if (name == "front")       { out = -y; right = x;  up = z; }
        else if (name == "back")   { out = y;  right = -x; up = z; }
        else if (name == "left")   { out = -x; right = -y; up = z; }
        else if (name == "right")  { out = x;  right = y;  up = z; }
        else if (name == "bottom") { out = -z; right = -x; up = y; }
        else                       { out = z;  right = x;  up = y; }
        width   = std::abs(right.dot(box.size()));
        height  = std::abs(up.dot(box.size()));
        through = std::abs(out.dot(box.size()));
        origin  = box.center() + out * (through / 2);
    }
    // What is added in the same order can lie outside the object. The middle stays where it was.
    void extend(const BoundingBoxf3 &box)
    {
        const double low = std::min(out.dot(box.min), out.dot(box.max)), high = std::max(out.dot(box.min), out.dot(box.max));
        const double top = std::max(out.dot(origin), high), bottom = std::min(out.dot(origin) - through, low);
        origin += out * (top - out.dot(origin));
        through = top - bottom;
    }
    static bool known(const std::string &name) { return name == "front" || name == "back" || name == "left" || name == "right" || name == "top" || name == "bottom"; }

    // From (right, up, out) on this side to the bed.
    Transform3d place(double u, double v, double w) const
    {
        Transform3d place = Transform3d::Identity();
        place.linear().col(0) = right;
        place.linear().col(1) = up;
        place.linear().col(2) = out;
        place.translation()   = origin + right * u + up * v + out * w;
        return place;
    }
};

// What rays from outside meet on a side of an object.
class Surface
{
    std::unique_ptr<AABBMesh> m_solid, m_hollow;
    TriangleMesh              m_solid_mesh, m_hollow_mesh; // the trees point into these
    const Side               &m_side;

public:
    // more: the solid and hollow bodies that are added before this one, in the coordinates of the object.
    Surface(const ModelObject &object, const Side &side, const std::vector<std::pair<const TriangleMesh *, bool>> &more) : m_side(side)
    {
        const Transform3d place = object.instances.front()->get_matrix();
        for (const auto volume : object.volumes) {
            if (!volume->is_model_part() && !volume->is_negative_volume()) continue;
            TriangleMesh mesh(volume->mesh());
            mesh.transform(place * volume->get_matrix(), true);
            (volume->is_model_part() ? m_solid_mesh : m_hollow_mesh).merge(mesh);
        }
        for (const auto &[added, hollow] : more) {
            TriangleMesh mesh(*added);
            mesh.transform(place, true);
            (hollow ? m_hollow_mesh : m_solid_mesh).merge(mesh);
        }
        if (!m_solid_mesh.empty()) m_solid = std::make_unique<AABBMesh>(m_solid_mesh);
        if (!m_hollow_mesh.empty()) m_hollow = std::make_unique<AABBMesh>(m_hollow_mesh);
    }

    // How far the surface lies below the side of the bounding box, and optionally how thick the material is there.
    std::optional<double> depth(double u, double v, double *thickness = nullptr) const
    {
        if (!m_solid) return {};
        const Vec3d in   = -m_side.out;
        Vec3d       from = m_side.place(u, v, 1) * Vec3d::Zero();
        auto        hit  = m_solid->query_ray_hit(from, in);
        // Exactly between two triangles, such as in the middle of a block that was turned, a ray can slip through.
        for (const Vec2d &aside : {Vec2d(0.0031, 0.0017), Vec2d(-0.0023, 0.0037), Vec2d(0.0013, -0.0041)}) {
            if (hit.is_hit()) break;
            from = m_side.place(u + aside.x(), v + aside.y(), 1) * Vec3d::Zero();
            hit  = m_solid->query_ray_hit(from, in);
        }
        if (!hit.is_hit()) return {};
        const Vec3d at = from + in * hit.distance();
        if (m_hollow && m_hollow->query_ray_hit(at, in).is_inside()) return {};
        if (thickness) {
            const auto end = m_solid->query_ray_hit(at + in * 0.01, in);
            *thickness = end.is_hit() ? end.distance() : 0;
        }
        return hit.distance() - 1;
    }

    struct Range { double from, to; };
    // The highest and the lowest point below a rectangle, or nothing if a part of it has no surface or differs more.
    // material: how much there has to be below the lowest point, everywhere. smooth: a curve is fine, but not a sudden
    // edge, such as that of the letters of another text.
    std::optional<Range> range(double u, double v, double width, double height, double material, double most, bool smooth = false) const
    {
        const auto found = measure(u, v, width, height, material, most, 1.5, 24, false);
        return found && smooth ? measure(u, v, width, height, material, most, 0.4, 250, true) : found; // close enough to notice an edge
    }

private:
    std::optional<Range> measure(double u, double v, double width, double height, double material, double most, double step, int limit, bool smooth) const
    {
        Range     found{std::numeric_limits<double>::max(), std::numeric_limits<double>::lowest()};
        double    end = std::numeric_limits<double>::max(); // where the material stops first
        const int columns = std::clamp(int(width / step), 2, limit), rows = std::clamp(int(height / step), 2, limit / 2);
        // At an edge the slope changes at once, and on a curve bit by bit. 3 values in a line show that.
        const double        edge = 0.12; // less than one layer
        std::vector<double> line(columns + 1), above(columns + 1), higher(columns + 1); // this row and the two before it
        for (int row = 0; row <= rows; ++row)
            for (int column = 0; column <= columns; ++column) {
                double     thickness = 0;
                const auto at        = depth(u + width * (double(column) / columns - 0.5), v + height * (double(row) / rows - 0.5), material > 0 ? &thickness : nullptr);
                if (!at) return {};
                line[column] = *at;
                if (smooth && column > 1 && std::abs(line[column] - 2 * line[column - 1] + line[column - 2]) > edge) return {};
                if (smooth && row > 1 && std::abs(line[column] - 2 * above[column] + higher[column]) > edge) return {};
                end        = std::min(end, *at + thickness);
                found.from = std::min(found.from, *at);
                found.to   = std::max(found.to, *at);
                if (found.to - found.from > most || (material > 0 && end < found.to + material)) return {};
                if (column == columns) {
                    std::swap(higher, above);
                    std::swap(above, line);
                }
            }
        return found;
    }
};

struct TextPlace { double letter = 0, u = 0, v = 0; Surface::Range range{0, 0}; };

// The place for a text: as close to the middle and as large as fits. A size or a place that is given stays.
// smallest and most: the limits for a size that is not given. An outline of 1 mm wide gives the width of a logo instead.
inline std::optional<TextPlace> find_text_place(const Surface &surface, const Side &side, const ExPolygons &outline_of_one_mm, double letter, const std::optional<Vec2d> &at, double material, double smallest = 3., double most_letter = 20.)
{
    const BoundingBox box   = get_extents(outline_of_one_mm);
    const double      width = unscale<double>(box.size().x()), height = unscale<double>(box.size().y()); // per mm of letter height
    std::vector<Vec2d> places;
    if (at) places.push_back(*at);
    else {
        for (int i = -4; i <= 4; ++i)
            for (int k = -4; k <= 4; ++k) places.emplace_back(side.width * i / 10, side.height * k / 10);
        std::stable_sort(places.begin(), places.end(), [](const Vec2d &a, const Vec2d &b) { return a.squaredNorm() < b.squaredNorm(); });
    }
    const double largest = letter > 0 ? letter : std::min({most_letter, 0.85 * side.width / width, 0.7 * side.height / height});
    // Rather smaller letters on a flat place than large ones that bridge a curve.
    for (double most : {0.2, 1.2})
        for (double size = largest; size >= (letter > 0 ? letter : smallest); size *= 0.85) {
            for (const Vec2d &place : places) {
                const double w = width * size, h = height * size;
                if (std::abs(place.x()) + w / 2 > side.width / 2 || std::abs(place.y()) + h / 2 > side.height / 2) continue;
                if (const auto range = surface.range(place.x(), place.y(), w, h, material, most, true)) return TextPlace{size, place.x(), place.y(), *range};
            }
            if (letter > 0) break;
        }
    return {};
}

// A shape that stands on z = 0. x and y are its width and depth, or its diameter and that of the hole in a ring.
inline TriangleMesh make_shape(const std::string &kind, const Vec3d &size)
{
    if (kind == "sphere") return TriangleMesh(its_make_sphere(size.x() / 2, PI / 36));
    if (kind == "cone") return TriangleMesh(its_make_cone(size.x() / 2, size.z(), PI / 48));
    ExPolygon outline;
    if (kind == "box") {
        const double x = size.x() / 2, y = size.y() / 2;
        outline.contour.points = {Point::new_scale(-x, -y), Point::new_scale(x, -y), Point::new_scale(x, y), Point::new_scale(-x, y)};
    } else if (kind == "hexagon")
        outline.contour = circle(size.x() / std::cos(PI / 6), 6); // the size is that of a wrench
    else
        outline.contour = circle(size.x());
    if (kind == "ring" || kind == "loop") {
        outline.holes.push_back(circle(size.y()));
        outline.holes.back().reverse();
    }
    return body({outline}, size.z());
}

// The outline of a plate with rounded corners below a text or a logo, with room for a hole on the left if asked for.
inline ExPolygons sign_outline(const ExPolygons &text, double margin, bool hole)
{
    const double      drill  = 4;
    const BoundingBox box    = get_extents(text);
    const coord_t     left   = box.min.x() - (hole ? coord_t(scale_(drill + 2.)) : 0);
    Polygon           core;
    core.points = {Point(left, box.min.y()), Point(box.max.x(), box.min.y()), Point(box.max.x(), box.max.y()), Point(left, box.max.y())};
    ExPolygons plate = offset_ex(ExPolygon(core), float(scale_(margin)), ClipperLib::jtRound, scale_(0.05));
    if (hole) {
        Polygon round = circle(drill);
        round.translate(Point(left - coord_t(scale_(margin)) + coord_t(scale_(2. + drill / 2)), box.center().y()));
        plate = diff_ex(plate, Polygons{round});
    }
    return plate;
}

inline TriangleMesh make_sign(const ExPolygons &text, double letter, double thickness, bool hole) { return body(sign_outline(text, std::max(2., 0.45 * letter), hole), thickness); }

}}} // namespace Slic3r::GUI::AssistantShapes

#endif
