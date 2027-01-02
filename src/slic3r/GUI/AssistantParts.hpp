#ifndef slic3r_AssistantParts_hpp_
#define slic3r_AssistantParts_hpp_

#include "AssistantShapes.hpp"
#include "slic3r/Utils/WxFontUtils.hpp"
#include "libslic3r/PaintReproject.hpp"
#include "libslic3r/QuadricEdgeCollapse.hpp"
#include "libslic3r/TriangleMeshDeal.hpp"

// What the menus of Bambu Studio do with the model of an object or a part, without the selection, the questions and
// the snapshots of those menus. The caller takes one snapshot and refreshes the object list.
namespace Slic3r { namespace GUI { namespace AssistantParts {

inline bool painted(const ModelVolume &part)
{
    return part.is_mm_painted() || part.is_seam_painted() || part.is_fdm_support_painted() || part.is_fuzzy_skin_facets_painted();
}

// After the triangles of a part were replaced.
inline void new_mesh(ModelVolume &part)
{
    part.calculate_convex_hull();
    part.invalidate_convex_hull_2d();
    part.set_new_unique_id(); // so that the 3D view shows the new one
}

// Painting is put on the new triangles as well as possible.
inline void replace_mesh(ModelVolume &part, TriangleMesh &&mesh)
{
    if (painted(part)) part.set_mesh_keep_paint(std::move(mesh));
    else part.set_mesh(std::move(mesh));
    new_mesh(part);
}

// How many triangles stay of this many. A very small model would lose its shape.
inline size_t simplified(size_t triangles, double percent) { return triangles < 100 ? triangles : std::max<size_t>(50, size_t(std::llround(triangles * percent / 100))); }

// Empty if nothing changes.
inline indexed_triangle_set simplified(const TriangleMesh &mesh, double percent, const std::function<void()> &check, const std::function<void(int)> &progress)
{
    const size_t wanted = simplified(mesh.facets_count(), percent);
    if (wanted >= mesh.facets_count()) return {};
    indexed_triangle_set shape = mesh.its;
    float                error = std::numeric_limits<float>::max();
    its_quadric_edge_collapse(shape, uint32_t(wanted), &error, check, progress);
    return shape;
}

// Every triangle becomes four, and corners become round. Returns false if the model has errors.
inline bool smooth(ModelVolume &part)
{
    bool         ok   = false;
    TriangleMesh mesh = TriangleMeshDeal::smooth_triangle_mesh(part.mesh(), ok);
    if (ok) replace_mesh(part, std::move(mesh));
    return ok;
}

// The model was made in another unit than mm, like ModelObject::convert_units().
struct Unit { double factor; bool inches; bool back; };
inline std::optional<Unit> unit(const std::string &name)
{
    if (name == "inch") return Unit{25.4, true, false};
    if (name == "inch back") return Unit{1 / 25.4, true, true};
    if (name == "meter") return Unit{1000., false, false};
    if (name == "meter back") return Unit{0.001, false, true};
    return {};
}
inline bool converted(const ModelVolume &part, const Unit &unit) { return unit.inches ? part.source.is_converted_from_inches : part.source.is_converted_from_meters; }
inline void convert(ModelVolume &part, const Unit &unit)
{
    TriangleMesh mesh(part.mesh()); // of its own, because copies and the undo history use the same one
    mesh.scale(float(unit.factor));
    part.set_mesh(std::move(mesh)); // with the same triangles, so painting still fits
    part.set_offset(part.get_offset() * unit.factor);
    (unit.inches ? part.source.is_converted_from_inches : part.source.is_converted_from_meters) = !unit.back;
    new_mesh(part);
}

// A new part that is all of these together, with their colours painted on it if those differ. The parts themselves stay,
// so the caller removes them.
inline ModelVolume *merge(ModelObject &object, const std::vector<ModelVolume *> &parts, const std::function<int(const ModelVolume &)> &filament)
{
    TriangleMesh                   mesh;
    std::vector<PaintSourceVolume> sources;
    const bool same = std::all_of(parts.begin(), parts.end(), [&](const ModelVolume *part) { return filament(*part) == filament(*parts.front()); });
    for (const auto part : parts) {
        PaintSourceVolume source;
        source.mesh                  = &part->mesh();
        source.supported             = &part->supported_facets;
        source.seam                  = &part->seam_facets;
        source.mmu                   = &part->mmu_segmentation_facets;
        source.fuzzy                 = &part->fuzzy_skin_facets;
        source.source_to_destination = part->get_matrix();
        source.base_filament         = same ? 0 : std::max(1, filament(*part));
        sources.push_back(source);
        TriangleMesh own(part->mesh());
        own.transform(part->get_matrix(), true);
        mesh.merge(own);
    }
    const ModelVolume &first  = *parts.front();
    ModelVolume       *merged = object.add_volume(std::move(mesh), first.type());
    merged->name = first.name;
    merged->config.assign_config(first.config);
    if (!same || std::any_of(parts.begin(), parts.end(), [](const ModelVolume *part) { return painted(*part); }))
        (void) reproject_paint_from_volumes(merged->mesh(), sources, merged->supported_facets, merged->seam_facets, merged->mmu_segmentation_facets, merged->fuzzy_skin_facets, nullptr, nullptr, nullptr, true);
    return merged;
}

// Loose pieces of one part become parts of the same object.
inline bool split(ModelObject &object, ModelVolume &part, size_t filaments)
{
    const Transform3d place = object.instances.empty() ? part.get_matrix() : Transform3d(object.instances.front()->get_matrix() * part.get_matrix());
    const size_t      count = object.volumes.size();
    part.split(unsigned(filaments), float(std::fabs(place.matrix().block(0, 0, 3, 3).determinant())));
    return object.volumes.size() > count;
}

// The font that Bambu Studio made a text with, if this computer has it.
inline Emboss::FontFileWithCache font_of(const TextInfo &text)
{
    const auto &style = text.text_configuration.style;
    if (style.path.empty() || style.type != WxFontUtils::get_current_type()) return {};
    const wxFont font = WxFontUtils::load_wxFont(style.path);
    return font.IsOk() ? Emboss::FontFileWithCache(WxFontUtils::create_font_file(font)) : Emboss::FontFileWithCache();
}

struct NewText { TriangleMesh mesh; double smaller = 1; };
// The same letters with another text, at the place of the old one: in the font that the old text turns out to be in. Not wider
// than the old text or room. Nothing if the part does not look like that text, such as one that follows a curved surface.
inline std::optional<NewText> change_text(const ModelVolume &part, const std::string &before, const std::string &after, double room)
{
    const TriangleMesh  &mesh = part.mesh();
    const BoundingBoxf3  box  = mesh.bounding_box();
    const Vec3d          size = box.size();
    if (mesh.empty() || size.minCoeff() < 0.01) return {};
    for (const auto &point : mesh.its.vertices)
        if (std::min(std::abs(point.z() - box.min.z()), std::abs(point.z() - box.max.z())) > 0.01 * size.z() + 0.001) return {};

    auto try_font = [&](Emboss::FontFileWithCache &font, const FontProp &style) -> std::optional<NewText> {
        const ExPolygons old = AssistantShapes::text_shapes(font, before, style);
        if (old.empty()) return {};
        const BoundingBox was = get_extents(old);
        if (was.size().x() <= 0 || was.size().y() <= 0) return {};
        const double wide = size.x() / was.size().x(), high = size.y() / was.size().y(); // mm for each unit of the font
        if (std::abs(wide / high - 1) > 0.05) return {};
        ExPolygons text = AssistantShapes::text_shapes(font, after, style);
        for (auto &other : AssistantShapes::text_fonts())
            if (text.empty()) text = AssistantShapes::text_shapes(other, after, FontProp()); // characters that the font does not have
        if (text.empty()) return {};
        const BoundingBox is = get_extents(text);
        NewText result;
        result.smaller = std::min(1., std::max(size.x(), room) / (is.size().x() * high));
        const double scale = high * result.smaller;
        for (auto &shape : text) {
            shape.translate(Point(-is.center().x(), -was.min.y()));
            shape.scale(scale / SCALING_FACTOR);
        }
        result.mesh = AssistantShapes::body(text, size.z());
        result.mesh.translate(float(box.center().x()), float(box.min.y() + (1 - result.smaller) * size.y() / 2), float(box.min.z()));
        return result;
    };
    if (part.is_text())
        if (auto own = font_of(part.get_text_info()); own.has_value())
            if (auto result = try_font(own, part.get_text_info().text_configuration.style.prop)) return result;
    for (auto &font : AssistantShapes::text_fonts())
        if (auto result = try_font(font, FontProp())) return result;
    return {};
}

}}} // namespace Slic3r::GUI::AssistantParts

#endif
