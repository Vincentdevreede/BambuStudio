#ifndef slic3r_AssistantDrawing_hpp_
#define slic3r_AssistantDrawing_hpp_

#include "AssistantShapes.hpp"
#include "libslic3r/MeshBoolean.hpp"
#include "libslic3r/Triangulation.hpp"
#include <nlohmann/json.hpp>
#include <chrono>
#include <deque>
#include <map>
#include <new>
#include <set>

// Drawings of the assistant: solid and hollow pieces that become one model.
namespace Slic3r { namespace GUI { namespace AssistantDrawing {

using Json = nlohmann::json;
using Ring = std::vector<Vec2d>; // a closed outline in mm

struct Piece
{
    std::string shape, text, part; // part: the name of the part of the object it belongs to
    bool        hole = false, smooth = false;
    int         slot = 1, count = 1; // count: copies around the z axis of the drawing
    Vec3d       size = Vec3d::Zero(), at = Vec3d::Zero(), turn = Vec3d::Zero();
    double      taper = 0, corner = 0, round = 0;
    Ring        points;

    // Of a piece that normalize_assistant_reply() let through.
    explicit Piece(const Json &row)
    {
        auto vec = [&row](const char *key) { return Vec3d(row[key][0], row[key][1], row[key][2]); };
        shape  = row["shape"];
        text   = row["text"];
        part   = row["part"];
        hole   = row["hole"];
        smooth = row["smooth"];
        slot   = std::max(1, row["slot"].get<int>());
        count  = std::max(1, row["count"].get<int>());
        size   = vec("size");
        at     = vec("at");
        turn   = vec("turn");
        taper  = row["taper"];
        corner = row["corner"];
        round  = row["round"];
        for (size_t i = 0; i + 1 < row["points"].size(); i += 2) points.emplace_back(row["points"][i].get<double>(), row["points"][i + 1].get<double>());
    }
};

// What the provider gets to see again later, without the fields that say nothing.
inline Json compact(const Json &pieces)
{
    Json rows = Json::array();
    for (const auto &piece : pieces) {
        Json row = Json::object();
        for (const auto &[key, value] : piece.items()) {
            const bool nothing = value == Json(0) || value == Json(false) || value == Json("") || value == Json::array() || value == Json({0, 0, 0});
            if (!nothing) row[key] = value;
        }
        rows.push_back(row);
    }
    return rows;
}

inline Polygon polygon_of(const Ring &ring)
{
    Polygon polygon;
    for (const Vec2d &point : ring) polygon.points.emplace_back(Point::new_scale(point.x(), point.y()));
    return polygon;
}

inline double cross(const Vec2d &a, const Vec2d &b) { return a.x() * b.y() - a.y() * b.x(); }

inline double area(const Ring &ring)
{
    double twice = 0;
    for (size_t i = 0; i < ring.size(); ++i) twice += cross(ring[i], ring[(i + 1) % ring.size()]);
    return twice / 2;
}

inline bool simple(const Ring &ring)
{
    const ExPolygons parts = union_ex(Polygons{polygon_of(ring)});
    const double     own   = std::abs(area(ring));
    return parts.size() == 1 && parts[0].holes.empty() && std::abs(parts[0].area() * SCALING_FACTOR * SCALING_FACTOR - own) < 1e-3 * own + 1e-3;
}

inline bool convex(const Ring &ring)
{
    for (size_t i = 0, n = ring.size(); i < n; ++i)
        if (cross(ring[(i + 1) % n] - ring[i], ring[(i + 2) % n] - ring[(i + 1) % n]) < -1e-9) return false;
    return true;
}

// The separate parts of an outline that crosses or touches itself, without the crumbs. Usually it is one.
inline ExPolygons parts_of(const Ring &ring)
{
    ExPolygons   parts = union_ex(Polygons{polygon_of(area(ring) < 0 ? Ring(ring.rbegin(), ring.rend()) : ring)});
    double       total = 0;
    for (const auto &part : parts) total += part.area();
    const double crumb = std::min(0.01 * total, 0.5 / SCALING_FACTOR / SCALING_FACTOR);
    for (auto &part : parts) part.holes.erase(std::remove_if(part.holes.begin(), part.holes.end(), [crumb](const Polygon &hole) { return std::abs(hole.area()) <= crumb; }), part.holes.end());
    parts.erase(std::remove_if(parts.begin(), parts.end(), [crumb](const ExPolygon &part) { return part.area() <= crumb; }), parts.end());
    return parts;
}

// Counterclockwise, without double points and without crossing itself. Empty if that is not one part.
inline Ring tidy(Ring ring)
{
    auto spaced = [](const Ring &from) {
        Ring to;
        for (const Vec2d &point : from)
            if (to.empty() || (point - to.back()).norm() > 0.01) to.push_back(point);
        while (to.size() > 1 && (to.front() - to.back()).norm() <= 0.01) to.pop_back();
        return to;
    };
    ring = spaced(ring);
    if (ring.size() < 3) return {};
    if (!simple(ring)) {
        const ExPolygons parts = parts_of(ring);
        if (parts.size() != 1 || !parts[0].holes.empty()) return {};
        ring.clear();
        for (const Point &point : parts[0].contour.points) ring.push_back(unscale(point));
        ring = spaced(ring);
        if (ring.size() < 3 || !simple(ring)) return {};
    }
    if (area(ring) < 0) std::reverse(ring.begin(), ring.end());
    return area(ring) < 0.01 ? Ring() : ring;
}

// A flowing line through the points. closed: also from the last one to the first.
inline Ring curve(const Ring &points, bool closed)
{
    const int n = int(points.size());
    if (n < 3) return points;
    auto at = [&](int i) { return closed ? points[(i + n) % n] : points[std::clamp(i, 0, n - 1)]; };
    const int steps = std::clamp(400 / n, 4, 12);
    Ring      line;
    for (int i = 0; i < (closed ? n : n - 1); ++i) {
        const Vec2d a = at(i - 1), b = at(i), c = at(i + 1), d = at(i + 2);
        for (int k = 0; k < steps; ++k) {
            const double t = double(k) / steps;
            line.push_back(0.5 * (2 * b + (c - a) * t + (2 * a - 5 * b + 4 * c - d) * t * t + (3 * b - a - 3 * c + d) * t * t * t));
        }
    }
    if (!closed) line.push_back(points.back());
    return line;
}

// The same outline a bit smaller, point by point. Nothing if it does not fit any more.
inline std::optional<Ring> inset(const Ring &ring, double by)
{
    const size_t n = ring.size();
    Ring         smaller;
    for (size_t i = 0; i < n; ++i) {
        const Vec2d  a = (ring[i] - ring[(i + n - 1) % n]).normalized(), b = (ring[(i + 1) % n] - ring[i]).normalized();
        const Vec2d  in_a(-a.y(), a.x()), in_b(-b.y(), b.x());
        const double share = 1 + in_a.dot(in_b);
        if (share < 0.1) return {};
        smaller.push_back(ring[i] + (in_a + in_b) * (by / share));
    }
    for (size_t i = 0; i < n; ++i) {
        const Vec2d edge = smaller[(i + 1) % n] - smaller[i];
        if (edge.norm() < 0.004 || edge.dot(ring[(i + 1) % n] - ring[i]) <= 0) return {};
    }
    if (!simple(smaller)) return {};
    return smaller;
}

// The triangles that fill an outline. Nothing if it crosses itself, even a little: that gives corners that are no points of it.
inline std::optional<Triangulation::Indices> fill(const Ring &ring)
{
    const auto triangles = Triangulation::triangulate(polygon_of(ring));
    if (triangles.size() + 2 != ring.size()) return {};
    for (const auto &corners : triangles)
        for (int k = 0; k < 3; ++k)
            if (size_t(corners[k]) >= ring.size()) return {};
    return triangles;
}

// An outline that stands up from z = 0. taper: how much smaller it is at the top, in percent. round: the radius of
// the upper edge.
inline indexed_triangle_set stand_up(const Ring &ring, double height, double taper, double round)
{
    const Vec2d middle = unscale(polygon_of(ring).centroid());
    auto        scaled = [&](double z) { return 1 - taper / 100 * z / height; };
    auto        resize = [&](double by) {
        Ring result;
        for (const Vec2d &point : ring) result.push_back(middle + (point - middle) * by);
        return result;
    };
    struct Level { double z, inset; };
    auto levels = [&](double radius) {
        std::vector<Level> list = {{0, 0}};
        if (radius < height - 1e-6) list.push_back({height - radius, 0});
        const int steps = 8;
        for (int i = 1; radius > 0.01 && i <= steps; ++i) list.push_back({height - radius + radius * std::sin(PI / 2 * i / steps), radius * (1 - std::cos(PI / 2 * i / steps))});
        return list;
    };
    round = std::clamp(round, 0., height);

    if (convex(ring)) {
        std::vector<Vec3f> points;
        for (const Level &level : levels(round)) {
            const double by = scaled(level.z);
            Polygons     outline;
            if (by > 0.002) outline = level.inset > 0 ? offset(polygon_of(resize(by)), -float(scale_(level.inset))) : Polygons{polygon_of(resize(by))};
            if (outline.empty()) points.emplace_back(float(middle.x()), float(middle.y()), float(level.z));
            for (const Polygon &part : outline)
                for (const Point &point : part.points) points.emplace_back(float(unscale<double>(point.x())), float(unscale<double>(point.y())), float(level.z));
        }
        return its_convex_hull(points);
    }

    const bool pointed = scaled(height) < 0.02;
    std::vector<std::pair<Ring, double>>  rings;
    std::optional<Triangulation::Indices> bottom, top;
    for (double radius = pointed ? 0. : round;; radius = radius < 0.1 ? 0. : radius / 2) { // a smaller radius if the outline is too narrow for it
        rings.clear();
        bool fits = true;
        for (const Level &level : levels(radius)) {
            if (pointed && level.z > height / 2) continue;
            auto part = level.inset > 0 ? inset(resize(scaled(level.z)), level.inset) : resize(scaled(level.z));
            if (!(fits = part.has_value())) break;
            rings.emplace_back(*part, level.z);
        }
        if (fits) {
            bottom = fill(rings.front().first);
            top    = fill(rings.back().first);
            fits   = bottom && top;
        }
        if (fits || radius == 0) break;
    }
    if (rings.empty()) return {};
    if (!bottom || !top) return AssistantShapes::body(parts_of(ring), height).its;

    indexed_triangle_set mesh;
    const int            n = int(ring.size());
    for (const auto &[outline, z] : rings)
        for (const Vec2d &point : outline) mesh.vertices.emplace_back(float(point.x()), float(point.y()), float(z));
    for (int level = 0; level + 1 < int(rings.size()); ++level)
        for (int i = 0; i < n; ++i) {
            const int a = level * n + i, b = level * n + (i + 1) % n;
            mesh.indices.emplace_back(a, b, b + n);
            mesh.indices.emplace_back(a, b + n, a + n);
        }
    auto close = [&](const Ring &outline, const Triangulation::Indices &triangles, int first, bool up) {
        for (const auto &corners : triangles) {
            const bool turns_left = cross(outline[corners[1]] - outline[corners[0]], outline[corners[2]] - outline[corners[0]]) > 0;
            if (turns_left == up) mesh.indices.emplace_back(first + corners[0], first + corners[1], first + corners[2]);
            else mesh.indices.emplace_back(first + corners[0], first + corners[2], first + corners[1]);
        }
    };
    const int last = int(rings.size() - 1) * n;
    close(rings.front().first, *bottom, 0, false);
    if (pointed) {
        mesh.vertices.emplace_back(float(middle.x()), float(middle.y()), float(height));
        for (int i = 0; i < n; ++i) mesh.indices.emplace_back(last + i, last + (i + 1) % n, int(mesh.vertices.size()) - 1);
    } else
        close(rings.back().first, *top, last, true);
    return mesh;
}

// A profile of (radius, height) goes around the z axis.
inline indexed_triangle_set spin(Ring profile)
{
    double widest = 0;
    for (Vec2d &point : profile) {
        if (point.x() < 0.01) point.x() = 0;
        widest = std::max(widest, point.x());
    }
    profile = tidy(profile);
    if (profile.empty()) return {};
    const int            around = std::clamp(int(widest * 6), 36, 144);
    indexed_triangle_set mesh;
    std::vector<int>     first;
    for (const Vec2d &point : profile) {
        first.push_back(int(mesh.vertices.size()));
        for (int i = 0; i < (point.x() == 0 ? 1 : around); ++i)
            mesh.vertices.emplace_back(float(point.x() * std::cos(2 * PI * i / around)), float(point.x() * std::sin(2 * PI * i / around)), float(point.y()));
    }
    for (size_t p = 0; p < profile.size(); ++p) {
        const size_t q     = (p + 1) % profile.size();
        const bool   p_mid = profile[p].x() == 0, q_mid = profile[q].x() == 0;
        for (int i = 0; i < around; ++i) {
            const int next = (i + 1) % around, a = first[p] + (p_mid ? 0 : i), b = first[p] + (p_mid ? 0 : next), c = first[q] + (q_mid ? 0 : i), d = first[q] + (q_mid ? 0 : next);
            if (!p_mid) mesh.indices.emplace_back(a, b, d);
            if (!q_mid) mesh.indices.emplace_back(a, d, c);
        }
    }
    return mesh;
}

inline Ring ellipse(double width, double depth)
{
    const int corners = std::clamp(int(std::max(width, depth) * 4), 32, 128);
    Ring      ring;
    for (int i = 0; i < corners; ++i) ring.emplace_back(width / 2 * std::cos(2 * PI * i / corners), depth / 2 * std::sin(2 * PI * i / corners));
    return ring;
}

// One piece at its place, without its copies. That is one mesh, or more for an outline that consists of separate parts.
// Empty if it cannot be made.
inline std::vector<indexed_triangle_set> make(const Piece &piece)
{
    Vec3d                size   = piece.size;
    double               low    = 0; // the underside, below the place of the piece
    indexed_triangle_set mesh;
    std::vector<indexed_triangle_set> meshes;
    const bool           drawn  = piece.shape == "outline" || piece.shape == "turned" || piece.shape == "text";
    if (!drawn) {
        if (size.y() <= 0) size.y() = piece.shape == "ring" ? size.x() / 5 : size.x();
        if (size.z() <= 0) size.z() = piece.shape == "ring" ? size.y() : size.x();
    }
    if (piece.shape != "turned" && ((!drawn && std::min(size.x(), size.y()) < 0.2) || size.z() < 0.1)) return {};

    if (piece.shape == "box") {
        const double x = size.x() / 2, y = size.y() / 2, r = std::min({piece.corner, x - 0.01, y - 0.01});
        Ring         ring;
        for (int side = 0; side < 4; ++side) {
            const Vec2d corner(side == 0 || side == 3 ? x - r : r - x, side < 2 ? y - r : r - y);
            for (int i = 0; i <= (r > 0.05 ? 12 : 0); ++i) ring.push_back(r > 0.05 ? Vec2d(corner + r * Vec2d(std::cos(PI / 2 * (side + i / 12.)), std::sin(PI / 2 * (side + i / 12.)))) : Vec2d(side == 0 || side == 3 ? x : -x, side < 2 ? y : -y));
        }
        mesh = stand_up(ring, size.z(), piece.taper, piece.round);
    } else if (piece.shape == "cylinder")
        mesh = stand_up(ellipse(size.x(), size.y()), size.z(), piece.taper, piece.round);
    else if (piece.shape == "sphere") {
        const double radius = std::max({size.x(), size.y(), size.z()}) / 2;
        mesh = its_make_sphere(1, std::clamp(2 * std::acos(1 - std::min(0.5, 0.01 / radius)), PI / 36, PI / 10)); // small ones need fewer triangles
        for (auto &vertex : mesh.vertices) vertex = Vec3f(float(vertex.x() * size.x() / 2), float(vertex.y() * size.y() / 2), float((vertex.z() + 1) * size.z() / 2));
    } else if (piece.shape == "ring") {
        const double middle = (size.x() - size.y()) / 2;
        if (middle < size.y() / 2 + 0.1) return {}; // no hole left
        Ring profile = ellipse(size.y(), size.z());
        for (Vec2d &point : profile) point += Vec2d(middle, size.z() / 2);
        mesh = spin(profile);
    } else if (piece.shape == "outline") {
        const Ring line = piece.smooth ? curve(piece.points, true) : piece.points;
        if (const Ring ring = tidy(line); !ring.empty()) meshes.push_back(stand_up(ring, size.z(), piece.taper, piece.round));
        else if (line.size() > 2)
            for (const ExPolygon &part : parts_of(line)) {
                Ring own;
                for (const Point &point : part.contour.points) own.push_back(unscale(point));
                own = part.holes.empty() ? tidy(own) : Ring();
                meshes.push_back(own.empty() ? AssistantShapes::body({part}, size.z()).its : stand_up(own, size.z(), piece.taper, piece.round));
            }
    } else if (piece.shape == "turned") {
        if (piece.points.size() < 3) return {};
        mesh = spin(piece.smooth ? curve(piece.points, false) : piece.points);
        const auto box = bounding_box(mesh);
        if (mesh.empty()) return {};
        low      = box.min.z();
        size.z() = box.size().z();
    } else if (piece.shape == "text") {
        const ExPolygons outline = AssistantShapes::text_outline(piece.text, size.y() > 0 ? size.y() : 6.);
        if (outline.empty()) return {};
        mesh = AssistantShapes::body(outline, size.z()).its;
    }
    if (meshes.empty()) meshes.push_back(std::move(mesh));
    BoundingBoxf3 box;
    for (auto &one : meshes) {
        if (one.empty() || size.z() <= 0) return {};
        if (its_volume(one) < 0) its_flip_triangles(one);
        box.merge(bounding_box(one));
    }

    // What takes material away starts and ends just outside, so that no film stays behind on a surface it ends at.
    // The points of an outline can lie anywhere, so what it turns around is not at 0.
    const Vec2d middle = piece.shape == "outline" ? Vec2d(box.center().x(), box.center().y()) : Vec2d(0, 0);
    const Vec3d half(middle.x(), middle.y(), low + size.z() / 2);
    Transform3d place = Transform3d::Identity();
    place.translate(piece.at + half);
    for (int axis : {2, 1, 0}) place.rotate(Eigen::AngleAxisd(Geometry::deg2rad(piece.turn[axis]), Vec3d(Vec3d::Unit(axis))));
    if (piece.hole) place.scale(Vec3d(1, 1, 1 + 0.02 / size.z()));
    place.translate(-half);
    for (auto &one : meshes) its_transform(one, place);
    return meshes;
}

using Key = std::pair<std::string, int>; // the name that the provider gave a part, if any, and its filament
inline Key key_of(const Json &piece) { return {piece.value("part", std::string()), std::max(1, piece.value("slot", 1))}; }

struct Result
{
    struct Part { Key key; TriangleMesh mesh; int slot() const { return key.second; } };
    std::vector<Part> parts;      // one per name and filament
    int               failed = 0; // the number of the piece that cannot be made, from 1
    bool              heavy  = false; // too many triangles
    int               loose  = 0; // separate bodies, 0 if that is not known
    BoundingBoxf3     box;
};

// The mesh operations of Bambu Studio turn every surface outwards, also that of a closed hole, which would make it
// solid. A surface that lies in an odd number of others is that of a hole.
inline TriangleMesh with_closed_holes(const TriangleMesh &mesh)
{
    auto bodies = its_split(mesh.its);
    if (bodies.size() < 2) return mesh;
    std::vector<BoundingBoxf3> boxes;
    for (const auto &body : bodies) boxes.push_back(bounding_box(body));
    std::vector<std::unique_ptr<AABBMesh>> trees(bodies.size());
    std::vector<bool>                      inward;
    const Vec3d                            way = Vec3d(0.313, 0.471, 0.825).normalized(); // along no axis
    for (size_t i = 0; i < bodies.size(); ++i) {
        const auto &corners = bodies[i].indices.front();
        const Vec3d point   = ((bodies[i].vertices[corners[0]] + bodies[i].vertices[corners[1]] + bodies[i].vertices[corners[2]]) / 3.f).cast<double>();
        bool        inside  = false;
        for (size_t k = 0; k < bodies.size(); ++k) {
            if (k == i || !boxes[k].contains(point)) continue;
            if (!trees[k]) trees[k] = std::make_unique<AABBMesh>(bodies[k]);
            if (trees[k]->query_ray_hits(point, way).size() % 2) inside = !inside;
        }
        inward.push_back(inside);
    }
    indexed_triangle_set all;
    for (size_t i = 0; i < bodies.size(); ++i) {
        if ((its_volume(bodies[i]) < 0) != inward[i]) its_flip_triangles(bodies[i]);
        its_merge(all, bodies[i]);
    }
    return TriangleMesh(std::move(all));
}

// Where bodies only touch in an edge or a point, each of them gets corners of its own there. That does not change the
// shape, and without it Bambu Studio reports an error in the model.
inline indexed_triangle_set with_own_corners(indexed_triangle_set its)
{
    struct Side { int low, high, face, corner; bool up; };
    std::vector<Side> sides;
    std::vector<int>  group(its.indices.size() * 3); // corners of faces that belong together
    for (size_t i = 0; i < group.size(); ++i) group[i] = int(i);
    auto top  = [&group](int i) { while (group[i] != i) i = group[i] = group[group[i]]; return i; };
    for (int face = 0; face < int(its.indices.size()); ++face)
        for (int k = 0; k < 3; ++k) {
            const int a = its.indices[face][k], b = its.indices[face][(k + 1) % 3];
            sides.push_back({std::min(a, b), std::max(a, b), face, k, a < b});
        }
    std::sort(sides.begin(), sides.end(), [](const Side &a, const Side &b) { return std::tie(a.low, a.high, a.up, a.face) < std::tie(b.low, b.high, b.up, b.face); });
    // The angle of a face around its side.
    auto angle = [&its](const Side &side) {
        const Vec3d low = its.vertices[side.low].cast<double>(), along = (its.vertices[side.high].cast<double>() - low).normalized();
        const Vec3d u   = along.cross(std::abs(along.x()) < 0.9 ? Vec3d::UnitX() : Vec3d::UnitY()).normalized(), v = along.cross(u);
        const Vec3d to  = its.vertices[its.indices[side.face][(side.corner + 2) % 3]].cast<double>() - low;
        return std::atan2(to.dot(v), to.dot(u));
    };
    for (size_t first = 0, end; first < sides.size(); first = end) {
        for (end = first; end < sides.size() && sides[end].low == sides[first].low && sides[end].high == sides[first].high; ++end) {}
        std::vector<Side> down, up;
        for (size_t i = first; i < end; ++i) (sides[i].up ? up : down).push_back(sides[i]);
        for (const Side &one : up) { // the material lies clockwise of it, up to the nearest face the other way
            if (down.empty()) break;
            size_t best = 0;
            if (down.size() > 1) {
                const double from = angle(one);
                double       least = 10;
                for (size_t i = 0; i < down.size(); ++i) {
                    double turn = std::fmod(from - angle(down[i]) + 4 * PI, 2 * PI);
                    if (turn < 1e-7) turn = 2 * PI;
                    if (turn < least) { least = turn; best = i; }
                }
            }
            const Side other = down[best];
            down.erase(down.begin() + best);
            group[top(one.face * 3 + one.corner)]           = top(other.face * 3 + (other.corner + 1) % 3);
            group[top(one.face * 3 + (one.corner + 1) % 3)] = top(other.face * 3 + other.corner);
        }
    }
    std::vector<int>   owner(its.vertices.size(), -1); // the group that keeps the vertex
    std::map<int, int> copies;
    for (int i = 0; i < int(group.size()); ++i) {
        const int own    = top(i);
        int      &vertex = its.indices[i / 3][i % 3];
        if (owner[vertex] < 0) owner[vertex] = own;
        if (owner[vertex] == own) continue;
        const auto [copy, added] = copies.emplace(own, int(its.vertices.size()));
        if (added) its.vertices.push_back(Vec3f(its.vertices[vertex]));
        vertex = copy->second;
    }
    return its;
}

// The mesh as Bambu Studio finds no error in it, or nothing if that does not work out.
inline std::optional<TriangleMesh> without_errors(const TriangleMesh &mesh)
{
    if (!mesh.stats().has_any_issue()) return mesh;
    TriangleMesh own(with_own_corners(mesh.its));
    if (own.stats().has_any_issue()) return {};
    return own;
}

// While this exists, asking for more memory than there is gives an exception instead of ending the app.
struct MemoryGuard
{
    std::new_handler ending = std::set_new_handler(nullptr);
    ~MemoryGuard() { std::set_new_handler(ending); }
};

// Everything in a drawing has its flat bottom at the same height. The library cuts all bottoms that overlap into pieces,
// and with some tens of them that takes minutes and gives ten times as many triangles as needed. So from a certain number
// on, each gets a bottom of its own, a hundred thousandth of a mm lower than the one before it. What is taken away comes
// last, so nothing of the bottom stays behind in a hole.
// The library also looks along X to find out what is inside. With Z as its X it does not look along those bottoms.
// lean: how far everything leans over per mm of height, so that it does not look along upright walls either.
inline std::deque<TriangleMesh> prepared(std::vector<MeshBoolean::BooleanOperand> &operands, const Vec2d &lean)
{
    size_t count  = 0;
    double lowest = std::numeric_limits<double>::max();
    for (const auto &meshes : operands)
        for (const auto mesh : meshes) {
            ++count;
            lowest = std::min(lowest, mesh->bounding_box().min.z());
        }
    const float              step = count > 8 ? float(1e-5 + std::abs(lowest) * 5e-7) : 0.f;
    std::deque<TriangleMesh> all; // keeps the addresses
    for (auto &meshes : operands)
        for (auto &mesh : meshes) {
            indexed_triangle_set its = mesh->its;
            for (auto &v : its.vertices) {
                const double z = v.z() <= float(lowest) ? v.z() - step * all.size() : v.z();
                v = Vec3f(float(z), float(v.x() + lean.x() * z), float(v.y() + lean.y() * z));
            }
            mesh = &all.emplace_back(std::move(its));
        }
    return all;
}

inline const Vec3d &no_axis() // a direction along no axis
{
    static const Vec3d way = Vec3d(0.313, 0.471, 0.825).normalized();
    return way;
}

// A mesh with what is needed to ask whether a point is in its material.
struct Solid
{
    explicit Solid(const TriangleMesh &mesh) : its(mesh.its), box(mesh.bounding_box()), tree(mesh.its) {}
    bool has(const Vec3d &point) const { return box.contains(point) && tree.query_ray_hits(point, no_axis()).size() % 2 == 1; }

    const indexed_triangle_set &its;
    BoundingBoxf3               box;
    AABBMesh                    tree;
};

// Places spread over the surface, as far as they are in the area, each that deep under it. A few corners of large
// triangles say nothing about what happened in between.
inline std::vector<Vec3d> under_surface(const indexed_triangle_set &its, const BoundingBoxf3 &area, double depth, size_t most)
{
    double surface = 0;
    auto   corner  = [&its](const Vec3i32 &face, int i) -> Vec3d { return its.vertices[face[i % 3]].cast<double>(); };
    for (const auto &face : its.indices) surface += (corner(face, 1) - corner(face, 0)).cross(corner(face, 2) - corner(face, 0)).norm() / 2;
    const double       apart = std::max(0.2, std::sqrt(surface / 20000));
    std::vector<Vec3d> all;
    for (const auto &face : its.indices) {
        int longest = 0;
        for (int i = 1; i < 3; ++i)
            if ((corner(face, i + 1) - corner(face, i)).norm() > (corner(face, longest + 1) - corner(face, longest)).norm()) longest = i;
        const Vec3d  from = corner(face, longest), to = corner(face, longest + 1), top = corner(face, longest + 2), normal = (to - from).cross(top - from);
        const double length = (to - from).norm();
        if (normal.norm() < 1e-6) continue;
        const int    along = std::clamp(int(length / apart), 1, 1000), up = std::clamp(int(normal.norm() / length / apart), 1, 1000);
        const Vec3d  in    = depth * normal.normalized();
        for (int j = 0; j < up; ++j)
            for (int i = 0; i < along; ++i) {
                const double high  = up == 1 ? 1. / 3 : (j + 0.5) / up;
                const Vec3d  place = (from + (to - from) * ((i + 0.5) / along)) * (1 - high) + top * high - in;
                if (area.contains(place)) all.push_back(place);
            }
    }
    if (all.size() <= most) return all;
    std::vector<Vec3d> some;
    // Not at equal steps: they are in rows, and then it can be the same place in every row.
    for (size_t i = 0; i < most; ++i) some.push_back(all[size_t((i + std::fmod(i * 0.6180339887, 1.)) * all.size() / most)]);
    return some;
}

// Whether the result is what was asked: nothing is left inside what was taken away, and nothing else is missing. The
// library can give back the piece as it was, or without a whole part of it, closed and without an error.
inline bool is_right(const TriangleMesh &result, const std::vector<const TriangleMesh *> &solids, const std::vector<const TriangleMesh *> &away)
{
    std::deque<Solid>   from, holes;
    std::optional<Solid> made;
    if (!result.empty()) made.emplace(result);
    for (const auto mesh : solids) from.emplace_back(*mesh);
    for (const auto mesh : away) holes.emplace_back(*mesh);
    const size_t most  = std::clamp<size_t>(20000 / std::max<size_t>(1, from.size() + holes.size()), 24, 400);
    auto         in    = [](const std::deque<Solid> &all, const Vec3d &point) { return std::any_of(all.begin(), all.end(), [&point](const Solid &one) { return one.has(point); }); };
    auto         wrong = [](int bad, int tried) { return bad > std::max(1, tried / 8); };
    BoundingBoxf3 reach;
    for (const auto &solid : from) reach.merge(solid.box);
    for (const auto &hole : holes) {
        int tried = 0, left = 0;
        for (const Vec3d &point : under_surface(hole.its, reach, 0.03, most)) {
            if (!hole.has(point) || !in(from, point)) continue; // too thin there to tell, or there was nothing
            ++tried;
            if (made && made->has(point)) ++left;
        }
        if (wrong(left, tried)) return false;
    }
    for (const auto &solid : from) {
        int tried = 0, gone = 0;
        for (const Vec3d &point : under_surface(solid.its, solid.box, 0.03, most)) {
            if (!solid.has(point) || in(holes, point)) continue;
            ++tried;
            if (!made || !made->has(point)) ++gone;
        }
        if (wrong(gone, tried)) return false;
    }
    return true;
}

// How many separate bodies there are if the parts do not matter. Joining them for that is not needed, and the library
// can keep calculating forever on parts that were cut out of each other. Parts belong together where material of one
// lies right against that of the other. Nothing if there is doubt about it.
inline int loose_bodies(const std::vector<const TriangleMesh *> &parts)
{
    struct Body { TriangleMesh mesh; size_t part; };
    std::deque<Body>  bodies;
    std::deque<Solid> whole, solids; // whole: a part with its closed holes
    for (size_t i = 0; i < parts.size(); ++i) {
        const auto clean = without_errors(*parts[i]);
        if (!clean) return 0;
        whole.emplace_back(*parts[i]);
        // A closed hole has a negative volume. What only touches in a point or an edge breaks off, so that is loose.
        for (auto &piece : its_split(with_own_corners(clean->its)))
            if (its_volume(piece) > 0.01) bodies.push_back({TriangleMesh(std::move(piece)), i});
    }
    if (bodies.size() > 400) return 0;
    for (const auto &body : bodies) solids.emplace_back(body.mesh);
    std::vector<size_t> group(bodies.size());
    for (size_t i = 0; i < group.size(); ++i) group[i] = i;
    auto top = [&group](size_t i) { while (group[i] != i) i = group[i]; return i; };
    for (size_t a = 0; a < bodies.size(); ++a)
        for (size_t b = a + 1; b < bodies.size(); ++b) {
            if (bodies[a].part == bodies[b].part || top(a) == top(b)) continue;
            BoundingBoxf3 shared(solids[a].box.min.cwiseMax(solids[b].box.min) - Vec3d::Constant(0.05), solids[a].box.max.cwiseMin(solids[b].box.max) + Vec3d::Constant(0.05));
            if ((shared.max - shared.min).minCoeff() <= 0) continue;
            auto against = [&](size_t one, size_t other) {
                const auto points = under_surface(solids[one].its, shared, -0.02, 1500);
                return std::any_of(points.begin(), points.end(), [&](const Vec3d &point) { return solids[other].has(point) && whole[bodies[other].part].has(point); });
            };
            if (against(a, b) || against(b, a)) group[top(a)] = top(b);
        }
    int count = 0;
    for (size_t i = 0; i < group.size(); ++i) count += top(i) == i;
    return count;
}

// The result is checked, because surfaces or edges that only just touch can silently give an open or incomplete one.
// first: together one body, others: what is added to it (UNION) or taken away from it (A_NOT_B).
// Straight: the usual way. It makes errors where upright walls just touch, such as between two petals.
// Slant: the same while everything leans over. That goes well with such walls, but it can count material double where
// shapes share a side.
// Exact: the pieces two by two with a slower method. It stops at the given time, because the app waits for it.
enum class Way { Straight, Slant, OtherSlant, Exact };
using Until = std::chrono::steady_clock::time_point;
inline std::optional<TriangleMesh> combine(const std::vector<const TriangleMesh *> &first, const std::vector<const TriangleMesh *> &others, const char *how, Way way = Way::Straight, const Until &until = {})
{
    if (first.size() == 1 && others.empty()) return *first.front();
    // The library cannot deal with a mesh that has errors.
    std::vector<TriangleMesh> clean;
    clean.reserve(first.size() + others.size());
    auto usable = [&clean](const TriangleMesh *mesh) -> const TriangleMesh * {
        if (!mesh->stats().has_any_issue()) return mesh;
        auto better = without_errors(*mesh);
        if (!better) return nullptr;
        clean.push_back(std::move(*better));
        return &clean.back();
    };
    std::vector<MeshBoolean::BooleanOperand> operands(1);
    for (const auto mesh : first) operands[0].push_back(usable(mesh));
    for (const auto mesh : others) operands.push_back({usable(mesh)});
    for (const auto &meshes : operands)
        if (std::count(meshes.begin(), meshes.end(), nullptr)) return {};
    BoundingBoxf3 before;
    for (const auto &meshes : operands)
        for (const auto mesh : meshes) before.merge(mesh->bounding_box());
    // The result if it is closed and complete.
    auto checked = [&before, &first, &others, how](const std::vector<TriangleMesh> &made) -> std::optional<TriangleMesh> {
        TriangleMesh all;
        for (const auto &mesh : made) all.merge(mesh);
        if (its_num_open_edges(all.its) > 0) return {};
        if (how == std::string("UNION")) {
            const BoundingBoxf3 after = all.bounding_box();
            if (!after.defined || (after.min - before.min).norm() > 0.02 || (after.max - before.max).norm() > 0.02) return {};
        }
        all = with_closed_holes(all);
        const bool minus = how == std::string("A_NOT_B");
        std::vector<const TriangleMesh *> solids = first;
        if (!minus) solids.insert(solids.end(), others.begin(), others.end());
        if (!is_right(all, solids, minus ? others : std::vector<const TriangleMesh *>())) return {};
        return all;
    };
    try {
        const MemoryGuard guard;
        if (way == Way::Exact) {
            const bool                                 minus = how == std::string("A_NOT_B");
            std::deque<MeshBoolean::cgal::CGALMeshPtr> bodies, away;
            for (size_t i = 0; i < operands.size(); ++i)
                for (const auto mesh : operands[i]) (i > 0 && minus ? away : bodies).push_back(MeshBoolean::cgal::triangle_mesh_to_cgal(*mesh));
            while (bodies.size() > 1 || !away.empty()) {
                if (std::chrono::steady_clock::now() > until) return {};
                if (bodies.size() == 1 && MeshBoolean::cgal::empty(*bodies[0])) return TriangleMesh(); // everything is taken away
                // It can crash on a surface that is not closed or that crosses itself.
                for (const auto *mesh : {&*bodies[0], bodies.size() > 1 ? &*bodies[1] : &*away.front()})
                    if (MeshBoolean::cgal::empty(*mesh) || its_num_open_edges(MeshBoolean::cgal::cgal_to_triangle_mesh(*mesh).its) > 0 || MeshBoolean::cgal::does_self_intersect(*mesh)) return {};
                if (bodies.size() > 1) { // small ones first, that is a lot faster than one that keeps growing
                    MeshBoolean::cgal::plus(*bodies[0], *bodies[1]);
                    bodies.push_back(std::move(bodies[0]));
                    bodies.erase(bodies.begin(), bodies.begin() + 2);
                } else {
                    MeshBoolean::cgal::minus(*bodies[0], *away.front());
                    away.pop_front();
                }
            }
            if (MeshBoolean::cgal::empty(*bodies[0])) return TriangleMesh();
            return checked({MeshBoolean::cgal::cgal_to_triangle_mesh(*bodies[0])});
        }
        const Vec2d               lean   = way == Way::Slant ? Vec2d(0.375, 0.21875) : way == Way::OtherSlant ? Vec2d(-0.28125, 0.40625) : Vec2d(0, 0);
        const auto                meshes = prepared(operands, lean);
        std::vector<TriangleMesh> made;
        bool                      failed = false;
        MeshBoolean::make_boolean(operands, made, how, nullptr, nullptr, [&failed]() { failed = true; });
        if (failed) return {};
        for (auto &mesh : made) {
            indexed_triangle_set its = std::move(mesh.its);
            for (auto &v : its.vertices) v = Vec3f(float(v.y() - lean.x() * v.x()), float(v.z() - lean.y() * v.x()), v.x());
            mesh = TriangleMesh(std::move(its));
        }
        return checked(made);
    } catch (const std::exception &) { return {}; }
}

// its_volume() adds up in float, and that is too rough for a small hole in a large piece.
inline double volume_of(const TriangleMesh &mesh)
{
    if (mesh.empty()) return 0;
    const Vec3d middle = mesh.bounding_box().center();
    double      volume = 0;
    for (const auto &corners : mesh.its.indices) {
        const Vec3d a = mesh.its.vertices[corners[0]].cast<double>() - middle, b = mesh.its.vertices[corners[1]].cast<double>() - middle, c = mesh.its.vertices[corners[2]].cast<double>() - middle;
        volume += a.dot(b.cross(c)) / 6;
    }
    return volume;
}

// For what goes wrong in the usual way: a result without errors, or nothing. rough: the result with errors, if there is
// one. more: something will be added to the result, and for that it has to be as clean as possible.
// A slanted result can have too much material. So it has to have as much as the rough one or the other slanted one. The
// rough one is not exact, because of its errors, but it is never more than a few percent off.
// The slanted ways get a few seconds more than the exact one, because they are fast and a model with errors is of little use.
inline std::optional<TriangleMesh> careful(const std::vector<const TriangleMesh *> &first, const std::vector<const TriangleMesh *> &others, const char *how, const std::optional<TriangleMesh> &rough, const Until &until, bool more = false)
{
    size_t triangles = 0;
    for (const auto meshes : {&first, &others})
        for (const auto mesh : *meshes) triangles += mesh->facets_count();
    const bool             fast = !more && triangles > 30000; // the exact way would probably not be ready in time
    const std::vector<Way> ways = fast ? std::vector<Way>{Way::Slant, Way::OtherSlant, Way::Exact} : std::vector<Way>{Way::Exact, Way::Slant, Way::OtherSlant};
    std::vector<double>    known; // how much material there was in the other results
    if (rough) known.push_back(volume_of(*rough));
    for (const Way way : ways) {
        const bool exact = way == Way::Exact;
        if (std::chrono::steady_clock::now() > (exact ? until : until + std::chrono::seconds(3))) continue;
        auto result = combine(first, others, how, way, until);
        if (!result || !without_errors(*result)) continue;
        const double volume = volume_of(*result);
        if (rough && std::abs(volume - known.front()) > 0.03 * std::abs(known.front())) continue;
        if (exact || std::any_of(known.begin(), known.end(), [volume](double other) { return std::abs(volume - other) < 0.1 + std::min(5., 0.0005 * std::abs(other)); })) return result;
        known.push_back(volume);
    }
    return {};
}

inline std::vector<const TriangleMesh *> pointers(const std::vector<TriangleMesh> &meshes)
{
    std::vector<const TriangleMesh *> all;
    for (const auto &mesh : meshes) all.push_back(&mesh);
    return all;
}

// Each a few thousandths of a mm to the side, so that nothing coincides any more.
inline std::vector<TriangleMesh> spread(std::vector<TriangleMesh> meshes)
{
    for (size_t i = 0; i < meshes.size(); ++i) meshes[i].translate(0.0013f * (i % 4), 0.0017f * (i % 5), 0.f);
    return meshes;
}

// If they cannot become one body they stay as they are, on top of each other. That prints the same.
inline TriangleMesh join(const std::vector<TriangleMesh> &meshes, bool &joined, const Until &until)
{
    const auto whole = combine(pointers(meshes), {}, "UNION");
    if (whole && without_errors(*whole)) return *whole;
    if (const auto better = careful(pointers(meshes), {}, "UNION", whole, until)) return *better;
    if (whole && std::chrono::steady_clock::now() > until) return *whole;
    const auto moved = combine(pointers(spread(meshes)), {}, "UNION");
    if (moved && (!whole || without_errors(*moved))) return *moved;
    if (whole) return *whole;
    joined = false;
    TriangleMesh all;
    for (const auto &mesh : meshes) all.merge(mesh);
    return all;
}

// A solid piece, and what is taken away from it.
struct Cut { const TriangleMesh *mesh; std::vector<const TriangleMesh *> away; };

// First takes away from each piece what has to go, and then makes them one body at once. An operation on the result of
// another one is what goes wrong most. Pieces from which the same is taken away are cut together: on their own they would
// get walls in the same place, and the library can keep calculating forever on those.
// Nothing if there is an error in the result.
inline std::optional<TriangleMesh> cut_and_join(const std::vector<Cut> &cuts, const Until &until)
{
    std::map<const TriangleMesh *, Polygon> outlines; // seen from above, without hollows
    auto outline = [&outlines](const TriangleMesh *mesh) -> const Polygon & {
        auto found = outlines.find(mesh);
        return (found != outlines.end() ? found : outlines.emplace(mesh, mesh->convex_hull()).first)->second;
    };
    // Whether the hole can reach the piece. Better once too often than that a hole gets lost.
    auto reaches = [&outline](const TriangleMesh *hole, const TriangleMesh *piece) {
        return hole->bounding_box().intersects(piece->bounding_box()) && !intersection(Polygons{outline(hole)}, Polygons{outline(piece)}).empty();
    };
    std::vector<std::vector<const TriangleMesh *>> away(cuts.size()); // what can reach the piece
    std::vector<size_t>                            group(cuts.size());
    std::map<const TriangleMesh *, size_t>         user;
    auto top = [&group](size_t i) { while (group[i] != i) i = group[i]; return i; };
    for (size_t i = 0; i < cuts.size(); ++i) {
        group[i] = i;
        for (const auto mesh : cuts[i].away) {
            if (!reaches(mesh, cuts[i].mesh)) continue;
            away[i].push_back(mesh);
            group[top(i)] = top(user.emplace(mesh, i).first->second);
        }
    }
    std::deque<TriangleMesh>          made; // keeps the addresses
    std::vector<const TriangleMesh *> all;
    for (size_t first = 0; first < cuts.size(); ++first) {
        if (top(first) != first) continue; // it goes with another one
        std::vector<const TriangleMesh *> pieces, holes;
        for (size_t i = 0; i < cuts.size(); ++i) {
            if (top(i) != first) continue;
            pieces.push_back(cuts[i].mesh);
            for (const auto mesh : away[i])
                if (std::find(holes.begin(), holes.end(), mesh) == holes.end()) holes.push_back(mesh);
        }
        if (holes.empty()) {
            all.push_back(pieces.front());
            continue;
        }
        for (size_t i = 0; i < cuts.size(); ++i) // a piece that was drawn after the hole has to stay whole
            if (top(i) == first)
                for (const auto mesh : holes)
                    if (std::find(cuts[i].away.begin(), cuts[i].away.end(), mesh) == cuts[i].away.end() && reaches(mesh, cuts[i].mesh)) return {};
        auto rest = combine(pieces, holes, "A_NOT_B");
        if (!rest || !without_errors(*rest)) rest = careful(pieces, holes, "A_NOT_B", rest, until, true);
        if (!rest) return {};
        if (volume_of(*rest) < 1e-4) continue;
        made.push_back(std::move(*rest));
        all.push_back(&made.back());
    }
    if (all.empty()) return {};
    const auto whole = combine(all, {}, "UNION");
    if (whole && without_errors(*whole)) return whole;
    return careful(all, {}, "UNION", whole, until);
}

// The pieces in their order: a hole goes through everything that was drawn before it, and not through what comes after.
// Where filaments overlap the later piece counts.
inline Result build(const Json &rows)
{
    // Solid pieces of one part that follow each other. The result of one operation is not always clean enough for
    // the next one, so everything that comes later is taken out of the original pieces at once.
    struct Run { Key key; size_t holes_before; int number; std::vector<TriangleMesh> meshes; };
    struct Hole { int number; TriangleMesh mesh; };
    std::vector<Run>  runs;
    std::vector<Hole> holes;
    Result            result;
    const Until       until     = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    const Until       latest    = until + std::chrono::seconds(20); // after that it stops trying, so that the app does not hang
    int               number    = 0;
    size_t            triangles = 0;

    for (const auto &row : rows) {
        const Piece piece(row);
        const auto  made = make(piece);
        ++number;
        for (const auto &mesh : made) triangles += mesh.indices.size() * piece.count;
        result.failed = made.empty() ? number : 0;
        result.heavy  = triangles > 500000;
        if (result.failed || result.heavy) return result;
        const Key key(piece.part, piece.slot);
        if (!piece.hole && (runs.empty() || runs.back().key != key || runs.back().holes_before != holes.size())) runs.push_back({key, holes.size(), number, {}});
        for (int i = 0; i < piece.count; ++i)
            for (const auto &mesh : made) {
                indexed_triangle_set copy = mesh;
                its_transform(copy, Transform3d(Eigen::AngleAxisd(2 * PI * i / piece.count, Vec3d::UnitZ())));
                // Surfaces that should touch have to be exactly the same.
                for (auto &vertex : copy.vertices)
                    for (int axis = 0; axis < 3; ++axis) vertex[axis] = float(std::round(double(vertex[axis]) * 1000) / 1000);
                its_merge_vertices(copy);
                its_remove_degenerate_faces(copy);
                if (piece.hole) holes.push_back({number, TriangleMesh(std::move(copy))});
                else runs.back().meshes.emplace_back(std::move(copy));
            }
    }

    // In the order in which they were last used. The slicer lets a later part win where filaments overlap.
    std::map<Key, size_t> last;
    for (size_t i = 0; i < runs.size(); ++i) last[runs[i].key] = i;
    std::map<size_t, std::vector<TriangleMesh>> bodies; // by that order
    bool                                        joined = true;
    // What is taken away from a run, as far as it reaches the box.
    auto taken_from = [&](size_t i, const BoundingBoxf3 &box) {
        std::vector<std::pair<int, const TriangleMesh *>> later;
        for (size_t k = runs[i].holes_before; k < holes.size(); ++k) later.emplace_back(holes[k].number, &holes[k].mesh);
        // A later piece that ends up in an earlier part. Also in the same filament, because a part can get another one.
        for (size_t k = i + 1; k < runs.size(); ++k)
            if (last[runs[k].key] < last[runs[i].key])
                for (const auto &mesh : runs[k].meshes) later.emplace_back(runs[k].number, &mesh);
        later.erase(std::remove_if(later.begin(), later.end(), [&box](const auto &one) { return !box.intersects(one.second->bounding_box()); }), later.end());
        return later;
    };
    std::set<Key> ready; // the parts that are done
    auto          in_steps = [&runs](const Key &key) { return std::count_if(runs.begin(), runs.end(), [&key](const Run &run) { return run.key == key; }) > 1; };
    for (const auto &[key, order] : last) {
        if (!in_steps(key)) continue; // everything is taken away at once already
        std::vector<Cut> cuts;
        for (size_t i = 0; i < runs.size(); ++i)
            if (runs[i].key == key)
                for (const auto &mesh : runs[i].meshes) {
                    cuts.push_back({&mesh, {}});
                    for (const auto &one : taken_from(i, mesh.bounding_box())) cuts.back().away.push_back(one.second);
                }
        if (auto body = cut_and_join(cuts, until)) {
            bodies[order].push_back(std::move(*body));
            ready.insert(key);
        }
    }
    for (size_t i = 0; i < runs.size(); ++i) { // the others run by run
        const Run &run = runs[i];
        if (ready.count(run.key)) continue;
        BoundingBoxf3     box;
        std::vector<Hole> later;
        for (const auto &mesh : run.meshes) box.merge(mesh.bounding_box());
        for (const auto &one : taken_from(i, box)) later.push_back({one.first, *one.second});

        std::optional<TriangleMesh> body, rough; // rough: right, but with an error in the mesh
        if (later.empty()) body = join(run.meshes, joined, until);
        for (int attempt = 0; !body && attempt < 5; ++attempt) {
            if (attempt > 1 && std::chrono::steady_clock::now() > latest) break;
            std::vector<const TriangleMesh *> away;
            for (auto &hole : later) {
                if (attempt > 1) hole.mesh.translate(0.0017f, 0.0013f, -0.0011f); // a few thousandths of a mm avoids surfaces that coincide
                away.push_back(&hole.mesh);
            }
            const auto moved = attempt > 1 ? spread(run.meshes) : std::vector<TriangleMesh>();
            body             = attempt == 1 ? careful(pointers(run.meshes), away, "A_NOT_B", rough, until, in_steps(run.key)) : combine(pointers(attempt > 1 ? moved : run.meshes), away, "A_NOT_B");
            if (!body || without_errors(*body)) continue;
            if (!rough) rough = body;
            body.reset();
            if (attempt > 0 && std::chrono::steady_clock::now() > until) break; // it is good enough
        }
        if (!body) body = rough;
        if (!body) {
            const auto culprit = std::find_if(later.begin(), later.end(), [&run, &latest](const Hole &hole) { return std::chrono::steady_clock::now() < latest && !combine(pointers(run.meshes), {&hole.mesh}, "A_NOT_B"); });
            result.failed      = culprit == later.end() ? later.back().number : culprit->number;
            return result;
        }
        if (!body->empty() && body->volume() >= 0.01) bodies[last[run.key]].push_back(std::move(*body));
    }

    for (const auto &[order, meshes] : bodies) {
        result.parts.push_back({runs[order].key, join(meshes, joined, until)});
        result.box.merge(result.parts.back().mesh.bounding_box());
        if (auto better = without_errors(result.parts.back().mesh)) result.parts.back().mesh = std::move(*better);
    }
    std::vector<const TriangleMesh *> all;
    for (const auto &part : result.parts) all.push_back(&part.mesh);
    if (joined) result.loose = loose_bodies(all);
    return result;
}

}}} // namespace Slic3r::GUI::AssistantDrawing

#endif
