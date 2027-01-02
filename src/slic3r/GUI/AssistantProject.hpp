#pragma once
// What the assistant (AssistantPanel.hpp) knows about the project and what it can do with it. Everything a
// provider proposes is checked here against the live project, and carried out with the operations that
// Bambu Studio has itself. No provider code here. Included only through AssistantPanel.hpp.
#include "AssistantProcess.hpp"
#include "AssistantSession.hpp"
#include "AssistantProvider.hpp"
#include "AssistantDrawing.hpp"
#include "AssistantLogo.hpp"
#include "WipeTowerDialog.hpp"
#include "AssistantShapes.hpp"
#include "AssistantParts.hpp"
#include "AssistantLog.hpp"
#include "AssistantInfo.hpp"
#include "MainFrame.hpp"
#include "Project.hpp"
#include "DeviceCore/DevConfigUtil.h"
#include "GUI_Factories.hpp"
#include "GUI_ObjectList.hpp"
#include "PartPlate.hpp"
#include "Selection.hpp"
#include "Tab.hpp"
#include "Widgets/ProgressDialog.hpp"
#include "slic3r/Utils/FixModelByWin10.hpp"
#include "slic3r/Utils/UndoRedo.hpp"
#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/CutUtils.hpp"
#include "libslic3r/Emboss.hpp"
#include "libslic3r/GCode/GCodeProcessor.hpp"
#include "libslic3r/Layer.hpp"
#include "libslic3r/LocalesUtils.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/TriangleMeshSlicer.hpp"
#include <boost/thread.hpp>
#include <wx/datetime.h>
#include <atomic>
#include <functional>
#include <array>
#include <map>
#include <memory>
#include <set>

namespace Slic3r { namespace GUI {

class AssistantProject
{
protected:
    using Json = nlohmann::json;

    // What the user sees of each object: which parts, in which filament, at which place on the plate.
    struct PartLook { std::string name; bool solid; int slot; size_t facets; std::vector<bool> painted; Vec3d center; };
    using ObjectLook = std::pair<size_t, std::vector<PartLook>>; // object id and its parts

    static wxString utf(const std::string &text) { return wxString::FromUTF8(text.c_str()); }
    static std::string utf(const wxString &text) { return std::string(text.ToUTF8()); }
    // Names come from project files. Without line breaks and invisible or bidirectional characters
    // they cannot fake extra lines or hide what a confirmation is about.
    static wxString clean(const std::string &name, size_t limit = 60)
    {
        wxString text;
        for (wxUniChar c : utf(name)) {
            const auto code = c.GetValue();
            const bool hidden = code < 0x20 || (code >= 0x7F && code < 0xA0) || code == 0x061C || (code >= 0x200B && code <= 0x200F) ||
                                (code >= 0x2028 && code <= 0x202E) || (code >= 0x2060 && code <= 0x206F) || code == 0xFEFF;
            text += hidden ? wxUniChar('?') : c;
        }
        return text.length() > limit ? start_of(text, limit) + "..." : text;
    }
    // Not in the middle of a character of two units, because then nothing is left of the whole text in UTF-8.
    static wxString start_of(const wxString &text, size_t length)
    {
        if (sizeof(wxChar) == 2 && length > 0 && length < text.length() && text[length - 1].GetValue() >= 0xD800 && text[length - 1].GetValue() < 0xDC00) --length;
        return text.Left(length);
    }
    static wxString parts_text(int count) { return wxString::Format(count == 1 ? _L("%d part") : _L("%d parts"), count); }

    // ---- Project data -------------------------------------------------------------------------
    static double rounded(double value) { return std::round(value * 100) / 100; }

    // The objects, and which parts of them are selected.
    static Json capture_selected_objects(Plater *p)
    {
        std::set<std::pair<int, int>> selected;
        const auto &selection = p->get_selection();
        for (auto k : selection.get_volume_idxs())
            if (auto v = selection.get_volume(k)) selected.emplace(v->object_idx(), v->volume_idx());
        Json objects = capture_objects(p);
        for (auto &object : objects)
            for (auto &part : object["parts"])
                part["selected"] = selected.count({object["index"].get<int>(), part["index"].get<int>()}) != 0;
        return objects;
    }

    static Json capture(Plater *p)
    {
        Json state = {{"objects", Json::array()}};
        if (auto bundle = wxGetApp().preset_bundle) {
            state["printer"]  = bundle->printers.get_edited_preset().name;
            const auto &print = bundle->prints.get_edited_preset();
            state["process"]  = print.name;
            // What the user changed from the profile, with the value the profile has.
            state["changed_settings"] = Json::object();
            const auto &saved = bundle->prints.get_selected_preset().config;
            for (const auto &key : setting_keys())
                if (saved.has(key) && print.config.has(key) && *saved.option(key) != *print.config.option(key)) state["changed_settings"][key] = short_value(saved.opt_serialize(key));
        }
        auto plate = p->get_partplate_list().get_curr_plate();
        if (plate && !p->is_background_process_slicing()) {
            state["outside_plate"] = plate->has_outside_object();
            const auto bed = plate->get_build_volume();
            state["plate"] = {{"number", plate->get_index() + 1}, {"count", p->get_partplate_list().get_plate_count()},
                              {"x_mm", {rounded(bed.min.x()), rounded(bed.max.x())}}, {"y_mm", {rounded(bed.min.y()), rounded(bed.max.y())}}, {"height_mm", rounded(bed.size().z())}};
            if (plate_has_own(plate, "print_sequence")) state["plate"]["own_settings"]["print_sequence"] = plate->get_print_seq() == PrintSequence::ByObject ? "by object" : "by layer";
            if (plate_has_own(plate, "spiral_mode")) state["plate"]["own_settings"]["spiral_mode"] = plate->get_spiral_vase_mode();
            if (const Json stats = slice_stats(p); !stats.is_null()) {
                state["slice"]             = stats;
                state["slice"]["warnings"] = slice_warnings(p);
            }
        }
        state["info"]          = capture_info(p);
        state["layer_changes"] = capture_layer_changes(p);
        state["plate_type"]    = {{"value", bed_type(p)}, {"options", bed_types(p)}};
        state["settings"]  = capture_settings();
        state["filaments"] = capture_filaments(p);
        state["filament_settings"] = capture_filament_settings(p);
        state["objects"] = capture_selected_objects(p);
        return state;
    }

    // ---- Texts of the Project tab -------------------------------------------------------------
    // The names and descriptions that go with the project, as the project keeps them: a description is HTML.
    using InfoTexts = std::array<std::string, 4>;
    static const std::array<const char *, 4> &info_keys()
    {
        static const std::array<const char *, 4> keys = {"name", "description", "profile_name", "profile_description"};
        return keys;
    }
    static wxString info_title(size_t index) { return index == 0 ? _L("Model Name") : index == 1 ? _L("Description") : index == 2 ? _L("Profile name") : _L("Profile description"); }
    static InfoTexts info_texts(Plater *p)
    {
        InfoTexts texts;
        if (const auto info = p->model().model_info) { texts[0] = info->model_name; texts[1] = info->description; }
        if (const auto info = p->model().profile_info) { texts[2] = info->ProfileTile; texts[3] = info->ProfileDescription; }
        return texts;
    }
    static void set_info_texts(Plater *p, const InfoTexts &texts)
    {
        // New ones, because an earlier state of the project can share the old ones.
        auto &model   = p->model();
        auto  info    = model.model_info ? std::make_shared<ModelInfo>(*model.model_info) : std::make_shared<ModelInfo>();
        auto  profile = model.profile_info ? std::make_shared<ModelProfileInfo>(*model.profile_info) : std::make_shared<ModelProfileInfo>();
        info->model_name            = texts[0];
        info->description           = texts[1];
        profile->ProfileTile        = texts[2];
        profile->ProfileDescription = texts[3];
        model.model_info   = info;
        model.profile_info = profile;
        p->mark_project_dirty();
        if (auto page = wxGetApp().mainframe->m_project) page->update_model_data();
    }
    // The user is writing these texts at this moment; changing them now would lose that.
    static bool writes_info()
    {
        const auto page = wxGetApp().mainframe->m_project;
        return page && page->is_editing_page();
    }
    static wxString writes_info_text() { return _L("You are editing the Project tab. Save or cancel that first."); }
    static Json capture_info(Plater *p)
    {
        const auto texts = info_texts(p);
        Json       info  = {{"has_pictures_in_text", AssistantInfo::has_picture(texts[1]) || AssistantInfo::has_picture(texts[3])}};
        for (size_t i = 0; i < texts.size(); ++i) info[info_keys()[i]] = i % 2 ? AssistantInfo::to_text(texts[i]) : texts[i];
        return info;
    }

    // The colour of a filament as the project keeps it: the main one, all of them, and how they go together.
    using FilamentColour = std::array<std::string, 3>;
    static const std::array<const char *, 3> &colour_keys()
    {
        static const std::array<const char *, 3> keys = {"filament_colour", "filament_multi_colour", "filament_colour_type"};
        return keys;
    }
    static FilamentColour plain_colour(const std::string &code) { return {code, code, "1"}; }
    static FilamentColour filament_colour(size_t index)
    {
        FilamentColour colour;
        for (size_t i = 0; i < colour.size(); ++i)
            if (const auto option = wxGetApp().preset_bundle->project_config.option<ConfigOptionStrings>(colour_keys()[i]); option && index < option->values.size()) colour[i] = option->values[index];
        return colour;
    }

    // Name and colour of each filament. Parts refer to these by slot.
    static Json capture_filaments(Plater *p)
    {
        Json       filaments = Json::array();
        const auto bundle    = wxGetApp().preset_bundle;
        const auto colors    = p->get_extruder_colors_from_plater_config();
        for (size_t i = 0; bundle && i < bundle->filament_presets.size(); ++i) {
            const std::string code = i < colors.size() ? colors[i] : std::string();
            filaments.push_back({{"slot", i + 1}, {"name", bundle->filament_presets[i]}, {"color", code}, {"color_name", colour_name(code)}});
        }
        return filaments;
    }

    // Everything a change followed by an undo has to bring back.
    // The drawings of this project, by the shape they became, so also for a copy and after an undo.
    struct DrawnPart { size_t facets; std::string mesh; Transform3d place; AssistantDrawing::Key key; };
    struct Drawing { std::vector<DrawnPart> parts; Json pieces; };
    static std::vector<Drawing> &drawings()
    {
        static std::vector<Drawing> known;
        return known;
    }
    // Every triangle of a part, and what it is for.
    static std::string mesh_of(const ModelVolume &volume)
    {
        std::string text = std::to_string(int(volume.type())) + ":";
        auto        add  = [&text](const auto &list) { text += std::to_string(std::hash<std::string_view>()(std::string_view(reinterpret_cast<const char *>(list.data()), list.size() * sizeof(list[0])))) + " "; };
        add(volume.mesh().its.vertices);
        add(volume.mesh().its.indices);
        return text;
    }
    // Which part of the drawing each part of the object is, if the object is that drawing. Parts can be gone, but what is
    // left has to be the same and to lie the same to each other.
    static std::optional<std::vector<size_t>> parts_in(const ModelObject &object, const Drawing &drawing, std::vector<std::string> &meshes)
    {
        const auto  &volumes = object.volumes;
        const size_t left    = volumes.size();
        if (left == 0 || left > drawing.parts.size()) return {};
        meshes.resize(left);
        auto alike = [&](size_t i, const DrawnPart &part) {
            if (part.facets != volumes[i]->mesh().facets_count()) return false;
            if (meshes[i].empty()) meshes[i] = mesh_of(*volumes[i]);
            return part.mesh == meshes[i];
        };
        // Everything else follows from which one the first part is, so the first that fits is always right for the others.
        for (size_t first = 0; first + left <= drawing.parts.size(); ++first) {
            if (!alike(0, drawing.parts[first])) continue;
            const Transform3d   now = volumes[0]->get_matrix().inverse(), then = drawing.parts[first].place.inverse();
            std::vector<size_t> found = {first};
            for (size_t k = first + 1; found.size() < left && k + (left - found.size()) <= drawing.parts.size(); ++k) {
                const size_t i = found.size();
                if (alike(i, drawing.parts[k]) && ((now * volumes[i]->get_matrix()).matrix() - (then * drawing.parts[k].place).matrix()).cwiseAbs().maxCoeff() <= 0.001) found.push_back(k);
            }
            if (found.size() == left) return found;
        }
        return {};
    }
    // The names of the parts of a drawing in the list of objects, each different.
    template<class Part> static std::vector<std::string> part_names(const std::vector<Part> &parts, const std::string &object)
    {
        if (parts.size() == 1) return {object};
        std::vector<std::string> names;
        for (const auto &part : parts) {
            const std::string own  = utf(clean(part.key.first).Trim().Trim(false));
            const std::string base = own.empty() ? object + " " + std::to_string(names.size() + 1) : own;
            std::string       name = base;
            for (int n = 2; std::count(names.begin(), names.end(), name); ++n) name = base + " " + std::to_string(n);
            names.push_back(name);
        }
        return names;
    }
    static int slot_of(const ModelObject &object, const ModelVolume &volume)
    {
        return volume.config.has("extruder") ? volume.config.opt_int("extruder") : object.config.has("extruder") ? object.config.opt_int("extruder") : 0;
    }
    // The drawing that the object is, and which part of it each part of the object is. Nothing if its shape was changed.
    static const Drawing *drawn(const ModelObject &object, std::vector<size_t> &found)
    {
        const Drawing           *best = nullptr;
        std::vector<std::string> meshes;
        for (const auto &drawing : drawings()) {
            if (best && drawing.parts.size() > best->parts.size()) continue; // the one with the fewest parts gone
            if (auto parts = parts_in(object, drawing, meshes)) {
                best  = &drawing;
                found = std::move(*parts);
            }
        }
        return best;
    }
    // What the parts of the object are called in its drawing. Those are the names they have now, unless some of these are
    // the same: then they could not be told apart, so the drawing keeps its own names.
    static std::vector<std::string> names_in(const ModelObject &object, const Drawing &drawing, const std::vector<size_t> &found)
    {
        std::vector<std::string> names;
        for (const auto volume : object.volumes) names.push_back(volume->name);
        if (std::set<std::string>(names.begin(), names.end()).size() == names.size()) return names;
        const auto own = part_names(drawing.parts, object.name);
        for (size_t i = 0; i < names.size(); ++i) names[i] = own[found[i]];
        return names;
    }
    // With the parts that are left, and the names and filaments they have now. Nothing if its shape was changed since then,
    // because drawing it again would undo that.
    static std::optional<Json> drawing_of(const ModelObject &object)
    {
        std::vector<size_t> found;
        const Drawing      *best = drawn(object, found);
        if (!best) return {};
        const auto names  = names_in(object, *best, found);
        Json       pieces = Json::array();
        for (Json piece : best->pieces) {
            const auto key  = AssistantDrawing::key_of(piece);
            const auto part = std::find_if(best->parts.begin(), best->parts.end(), [&key](const DrawnPart &one) { return one.key == key; });
            if (!piece.value("hole", false) && part != best->parts.end()) {
                const auto at = std::find(found.begin(), found.end(), size_t(part - best->parts.begin()));
                if (at == found.end()) continue; // that part is gone
                const size_t i = at - found.begin();
                piece["slot"]  = std::max(1, slot_of(object, *object.volumes[i]));
                if (!key.first.empty() && best->parts.size() > 1) piece["part"] = names[i];
            }
            pieces.push_back(std::move(piece));
        }
        return pieces;
    }

    // The parts of an object, so that it can be recognised in the file: reading it can give a mesh another origin.
    static Json shape_of(const ModelObject &object)
    {
        Json  parts = Json::array();
        Vec3d first = Vec3d::Zero();
        for (const auto volume : object.volumes) {
            const auto box = volume->mesh().transformed_bounding_box(volume->get_matrix());
            if (parts.empty()) first = box.center();
            const Vec3d size = box.size(), at = box.center() - first;
            // How the corners are spread within the box. A hole at another place gives other averages.
            const auto &its   = volume->mesh().its;
            const auto  place = volume->get_matrix();
            const double half = std::max(0.001, size.maxCoeff() / 2);
            std::array<double, 12> sums{};
            for (const auto &corners : its.indices)
                for (int i = 0; i < 3; ++i) {
                    const Vec3d  c = (place * its.vertices[corners[i]].template cast<double>() - box.center()) / half;
                    const double terms[12] = {c.x(), c.y(), c.z(), c.x() * c.x(), c.y() * c.y(), c.z() * c.z(), c.x() * c.y(), c.y() * c.z(), c.z() * c.x(), c.x() * c.x() * c.x(), c.y() * c.y() * c.y(), c.z() * c.z() * c.z()};
                    for (size_t k = 0; k < sums.size(); ++k) sums[k] += terms[k];
                }
            Json spread = Json::array();
            for (double sum : sums) spread.push_back(sum / double(std::max<size_t>(1, its.indices.size() * 3)));
            parts.push_back({{"kind", int(volume->type())}, {"facets", volume->mesh().facets_count()}, {"size", {size.x(), size.y(), size.z()}}, {"at", {at.x(), at.y(), at.z()}}, {"spread", spread}});
        }
        return parts;
    }
    static bool same_shape(const Json &a, const Json &b)
    {
        if (!a.is_array() || !b.is_array() || a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i) {
            if (!a[i].is_object() || a[i].value("kind", Json()) != b[i].value("kind", Json()) || a[i].value("facets", Json()) != b[i].value("facets", Json())) return false;
            for (const char *key : {"size", "at"}) {
                const Json x = a[i].value(key, Json()), y = b[i].value(key, Json());
                if (!x.is_array() || !y.is_array() || x.size() != 3 || y.size() != 3) return false;
                for (size_t k = 0; k < 3; ++k)
                    if (!x[k].is_number() || !y[k].is_number() || !(std::abs(x[k].get<double>() - y[k].get<double>()) < 0.01)) return false;
            }
            if (!a[i].contains("spread")) continue; // the first version did not write it
            const Json &x = a[i]["spread"], &y = b[i]["spread"];
            if (!x.is_array() || x.size() != y.size()) return false;
            for (size_t k = 0; k < x.size(); ++k)
                if (!x[k].is_number() || !(std::abs(x[k].get<double>() - y[k].get<double>()) < 0.0002)) return false;
        }
        return true;
    }
    // The drawings that objects still are, for the project file. "of" tells which part of the drawing each part is.
    static std::string drawings_for_file(Plater *p)
    {
        Json   rows = Json::array();
        size_t size = 0;
        for (const auto object : p->model().objects) {
            std::vector<size_t> found;
            const Drawing      *drawing = drawn(*object, found);
            if (!drawing) continue;
            Json keys = Json::array();
            for (const auto &part : drawing->parts) keys.push_back({part.key.first, part.key.second});
            Json row = {{"pieces", drawing->pieces}, {"keys", keys}, {"of", found}, {"parts", shape_of(*object)}};
            if (std::find(rows.begin(), rows.end(), row) != rows.end()) continue; // a copy
            size += row.dump(-1, ' ', true, Json::error_handler_t::replace).size();
            if (size > 500000) break;
            rows.push_back(std::move(row));
        }
        return rows.empty() ? std::string() : Json({{"version", 1}, {"drawings", rows}}).dump(-1, ' ', true, Json::error_handler_t::replace);
    }
    // Remembers the drawings in the project file again. The file can come from someone else or be changed by another program,
    // so they are checked like an answer, and they only count for an object that still has that shape.
    static void read_drawings(Plater *p)
    {
        if (p->model().objects.empty()) return; // everything was deleted, and that can be undone
        drawings().clear();
        const auto info = p->model().model_info;
        if (!info) return;
        const auto item = info->metadata_items.find(assistant_drawings_key);
        if (item == info->metadata_items.end() || item->second.size() > 2000000) return;
        // Nothing in it lies deeper than this. Copying something that does would end the app.
        const Json file = Json::parse(item->second, [](int depth, Json::parse_event_t, Json &) { return depth < 10; }, false);
        if (!file.is_object() || file.value("version", Json()) != 1 || !file.contains("drawings") || !file["drawings"].is_array()) return;
        std::vector<Json> shapes(p->model().objects.size()); // of the objects that have no drawing yet, made when needed
        std::set<size_t>  taken;
        int               rows = 0;
        for (const auto &row : file["drawings"]) {
            if (++rows > 100 || drawings().size() >= 50) break;
            Json pieces;
            int  total = 0;
            if (!row.is_object() || !normalize_assistant_pieces(row.value("pieces", Json()), pieces, total)) continue;
            const Json keys = row.value("keys", Json()), of = row.value("of", Json()), parts = row.value("parts", Json());
            if (!keys.is_array() || keys.empty() || keys.size() > 400 || !of.is_array() || !parts.is_array() || of.empty() || of.size() != parts.size()) continue;
            Drawing drawing{{}, AssistantDrawing::compact(pieces)};
            for (const auto &key : keys)
                if (key.is_array() && key.size() == 2 && key[0].is_string() && key[1].is_number_integer()) drawing.parts.push_back({0, {}, Transform3d::Identity(), {key[0].get<std::string>(), key[1].get<int>()}}); // gone, unless it is found below
            bool      good = drawing.parts.size() == keys.size();
            long long last = -1; // the parts stay in the order of the drawing
            for (const auto &index : of) {
                good = good && index.is_number_integer() && index.get<long long>() > last && index.get<long long>() < (long long) keys.size();
                if (good) last = index.get<long long>();
            }
            if (!good) continue;
            const size_t before = drawings().size();
            for (size_t n = 0; n < shapes.size() && drawings().size() < 50; ++n) {
                const auto object = p->model().objects[n];
                if (taken.count(n) || object->volumes.size() != of.size()) continue;
                if (shapes[n].is_null()) shapes[n] = shape_of(*object);
                if (!same_shape(parts, shapes[n])) continue;
                taken.insert(n); // the next one can be a copy, which is in the file only once
                std::vector<std::string> meshes;
                if (std::any_of(drawings().begin() + before, drawings().end(), [&](const Drawing &known) { return parts_in(*object, known, meshes).has_value(); })) continue; // and is recognised by that one
                for (size_t i = 0; i < of.size(); ++i) {
                    const auto volume = object->volumes[i];
                    auto      &part   = drawing.parts[of[i].get<size_t>()];
                    part.facets = volume->mesh().facets_count();
                    part.mesh   = mesh_of(*volume);
                    part.place  = volume->get_matrix();
                }
                drawings().push_back(drawing);
            }
        }
    }

    static Json capture_objects(Plater *p)
    {
        Json objects = Json::array();
        int  i = 0;
        for (auto object : p->model().objects) {
            // Sizes as they are on the plate, so including scale and rotation.
            const Transform3d placed = object->instances.empty() ? Transform3d::Identity() : object->instances.front()->get_matrix();
            auto rounded3 = [](const Vec3d &size) { return Json{rounded(size.x()), rounded(size.y()), rounded(size.z())}; };
            BoundingBoxf3 total;
            Json row = {{"index", i++}, {"id", object->id().id}, {"name", object->name}, {"instances", object->instances.size()}, {"parts", Json::array()}};
            int  j   = 0;
            for (auto v : object->volumes) {
                const auto box = v->mesh().transformed_bounding_box(placed * v->get_matrix());
                if (v->is_model_part()) total.merge(box);
                const auto offset = v->get_offset();
                const int  slot = slot_of(*object, *v);
                const auto used = v->get_extruders(GlobalFeatureFilaments{}); // includes painted colours
                row["parts"].push_back({{"index", j++}, {"id", v->id().id}, {"name", v->name}, {"solid", v->is_model_part()},
                                        {"size_mm", rounded3(box.size())}, {"offset", {offset.x(), offset.y(), offset.z()}}, {"slot", slot}, {"slots", std::set<int>(used.begin(), used.end())}});
                auto &one = row["parts"].back();
                if (steers_support(v)) one["support"] = v->is_support_blocker() ? "block" : "add";
                if (v->is_text()) one["text"] = v->get_text_info().m_text;
                if (const int errors = errors_of(*v)) one["errors"] = errors;
                if (object->volumes.size() > 1)
                    for (const auto &key : setting_keys())
                        if (v->config.has(key)) one["settings"][key] = short_value(v->config.opt_serialize(key));
            }
            // Where the parts are in the object: from its middle to the right and to the back, and from its bottom up.
            for (size_t k = 0; total.defined && object->volumes.size() > 1 && k < object->volumes.size(); ++k) {
                const auto  v      = object->volumes[k];
                const Vec3d center = v->mesh().transformed_bounding_box(placed * v->get_matrix()).center();
                row["parts"][k]["center_mm"] = rounded3(Vec3d(center.x() - total.center().x(), center.y() - total.center().y(), center.z() - total.min.z()));
                if (v->is_negative_volume()) row["parts"][k]["kind"] = "negative";
                else if (v->is_modifier()) row["parts"][k]["kind"] = "modifier";
            }
            if (total.defined) {
                row["size_mm"]     = rounded3(total.size());
                row["position_mm"] = {rounded(total.center().x()), rounded(total.center().y())};
            }
            row["triangles"] = object->facets_count();
            if (!is_printable(*object)) row["printable"] = false;
            if (!object->layer_height_profile.empty()) row["variable_layer_height"] = true;
            if (const auto drawing = drawing_of(*object)) row["drawing"] = *drawing;
            row["plate"] = object->instances.empty() ? 0 : p->get_partplate_list().find_instance_belongs(i - 1, 0) + 1;
            for (const auto &key : setting_keys())
                if (object->config.has(key)) row["settings"][key] = short_value(object->config.opt_serialize(key));
            for (const auto &[range, config] : object->layer_config_ranges) {
                Json own = {{"from_mm", rounded(range.first)}, {"to_mm", rounded(range.second)}, {"settings", Json::object()}};
                for (const auto &key : setting_keys())
                    if (config.has(key)) own["settings"][key] = short_value(config.opt_serialize(key));
                row["ranges"].push_back(own);
            }
            objects.push_back(row);
        }
        return objects;
    }

    // Names of the profiles that fit the printer.
    static std::vector<std::string> profiles(Preset::Type type)
    {
        std::vector<std::string> names;
        const auto bundle = wxGetApp().preset_bundle;
        for (const auto &preset : (type == Preset::TYPE_PRINT ? bundle->prints : bundle->filaments).get_presets())
            if (preset.is_visible && preset.is_compatible && !preset.is_default && names.size() < 200) names.push_back(preset.name);
        return names;
    }

    static std::string bed_key(BedType type)
    {
        const auto &keys = print_config_def.get("curr_bed_type")->enum_values;
        return size_t(type) >= 1 && size_t(type) <= keys.size() ? keys[size_t(type) - 1] : std::string();
    }
    // The type a plate is sliced for: its own, or else that of the project.
    static std::string bed_type(Plater *p, int index = -1)
    {
        auto      &plates = p->get_partplate_list();
        const auto plate  = plates.get_plate(index < 0 ? plates.get_curr_plate_index() : index);
        return plate ? bed_key(plate->get_bed_type(true)) : std::string();
    }
    // Settings that a plate has for itself win from those of the project.
    static bool plate_has_own(const PartPlate *plate, const std::string &key)
    {
        return (key == "print_sequence" && plate->get_print_seq() != PrintSequence::ByDefault) || (key == "spiral_mode" && plate->has_spiral_mode_config());
    }
    static std::vector<std::string> bed_types(Plater *p)
    {
        std::vector<std::string> keys;
        for (const auto type : p->sidebar().get_cur_combox_bed_types()) keys.push_back(bed_key(type));
        return keys;
    }

    static bool is_printable(const ModelObject &object)
    {
        return object.instances.empty() || std::any_of(object.instances.begin(), object.instances.end(), [](const ModelInstance *instance) { return instance->printable; });
    }
    // How many mistakes the mesh of a part has, as the warning in the object list counts them.
    static int errors_of(const ModelVolume &part)
    {
        const auto &stats = part.mesh().stats();
        return part.get_repaired_errors_count() + stats.open_edges + (stats.has_any_issue() && !stats.open_edges ? 1 : 0);
    }
    static std::optional<ModelVolumeType> part_kind(const std::string &name)
    {
        static const std::map<std::string, ModelVolumeType> kinds = {{"solid", ModelVolumeType::MODEL_PART}, {"negative", ModelVolumeType::NEGATIVE_VOLUME}, {"modifier", ModelVolumeType::PARAMETER_MODIFIER},
                                                                     {"support blocker", ModelVolumeType::SUPPORT_BLOCKER}, {"support enforcer", ModelVolumeType::SUPPORT_ENFORCER}};
        const auto kind = kinds.find(name);
        return kind == kinds.end() ? std::nullopt : std::optional<ModelVolumeType>(kind->second);
    }
    static bool steers_support(const ModelVolume *v) { return v->is_support_blocker() || v->is_support_enforcer(); }

    // A surface that sticks out too far: its outline seen from above, without the place of the object on the plate,
    // and between which heights it is. A slope has another outline at every level.
    struct Overhang
    {
        struct Level { double from, to; ExPolygons outline; };
        std::vector<Level> levels;
        ExPolygons         outline; // of all levels together
        double             from = 0, to = 0, area = 0, gap = 0;
        bool               on_model = false; // what is below it
    };
    // Measurements of an object, kept until its shape, its orientation or the limit for overhangs changes.
    struct Check
    {
        using Shape = std::vector<std::pair<std::shared_ptr<const TriangleMesh>, Transform3d>>;
        Shape                 shape, holes; // holes: what is taken out of it
        int                   angle = 0;
        Json                  row;
        std::vector<Overhang> overhangs; // in the order of row
        int                   left_out = 0; // smaller ones that are not in the list
    };
    using Checks = std::map<size_t, Check>; // by object id
    struct TooSlow {};
    // What a measurement is about. Returns the number of triangles.
    static size_t measured_shape(const ModelObject &object, Check &check)
    {
        check.angle = object.config.has("support_threshold_angle") ? object.config.opt_int("support_threshold_angle") : print_config().opt_int("support_threshold_angle");
        const Transform3d place  = place_of(object);
        size_t            facets = 0;
        for (const auto v : object.volumes) {
            if (!v->is_model_part() && !v->is_negative_volume()) continue;
            (v->is_model_part() ? check.shape : check.holes).emplace_back(v->get_mesh_shared_ptr(), place * v->get_matrix());
            facets += v->mesh().facets_count();
        }
        return facets;
    }
    static bool same_measured(const Check &one, const Check &other)
    {
        const auto alike = [](const Check::Shape &a, const Check::Shape &b) {
            return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const auto &x, const auto &y) { return x.first == y.first && x.second.matrix() == y.second.matrix(); });
        };
        return one.angle == other.angle && alike(one.shape, other.shape) && alike(one.holes, other.holes);
    }

    // A quick measurement of what is hard to print, without looking at supports. The window waits for it, so
    // it stops after a moment; what is left is measured at the next question.
    static Json capture_checks(Plater *p, Checks &known)
    {
        Json            checks = Json::array();
        const std::uint64_t until  = assistant_ticks() + 1200;
        const auto      hurry  = [until] { if (assistant_ticks() > until) throw TooSlow(); };
        bool            first  = true;
        Checks          now;
        int             index  = -1;
        for (const auto object : p->model().objects) {
            ++index;
            if (object->instances.empty()) continue;
            Check check;
            const size_t facets = measured_shape(*object, check);
            if (check.shape.empty()) continue;
            const Check *same = nullptr;
            if (const auto old = known.find(object->id().id); old != known.end() && same_measured(check, old->second)) same = &old->second;
            for (const auto *others : {&now, &known}) // a copy of it
                for (auto other = others->begin(); !same && other != others->end(); ++other)
                    if (same_measured(check, other->second)) same = &other->second;
            if (same) check = Check(*same);
            else {
                const Json skipped = {{"not_measured", true}};
                try {
                    hurry();
                    check.row = facets > 600000 ? skipped : measure(check.angle, hurry, check);
                } catch (const TooSlow &) {
                    if (first && !p->is_background_process_slicing()) check.row = skipped; // even alone it takes too long, so do not try again
                }
                first = false;
            }
            Json row = check.row.is_null() ? Json{{"not_measured", true}} : check.row;
            row["object"] = index;
            checks.push_back(row);
            if (!check.row.is_null()) now[object->id().id] = check;
        }
        known = now;
        return checks;
    }

    // How an object stands on the plate, but not where.
    static Transform3d place_of(const ModelObject &object)
    {
        Transform3d place = object.instances.front()->get_matrix();
        place.translation().x() = place.translation().y() = 0;
        return place;
    }

    // Cuts through an object and compares every cut with the one below it. Parts of an object are taken together.
    static Json measure(int angle, const std::function<void()> &hurry, Check &check)
    {
        const double slope = std::tan((angle > 0 ? std::min(angle, 89) : 30) * PI / 180.), mm2 = SCALING_FACTOR * SCALING_FACTOR;
        std::vector<TriangleMesh> parts;
        BoundingBoxf3             box;
        for (const auto &[mesh, matrix] : check.shape) {
            parts.push_back(*mesh);
            parts.back().transform(matrix, true);
            box.merge(parts.back().bounding_box());
            hurry();
        }
        const double       step = std::max(0.2, box.size().z() / 150);
        std::vector<float> heights = {float(box.min.z() + 0.05)};
        for (double z = box.min.z() + 1.5 * step; z < box.max.z(); z += step) heights.push_back(float(z));
        std::vector<ExPolygons> cuts(heights.size());
        for (const auto &part : parts) {
            const auto own = slice_mesh_ex(part.its, heights, hurry);
            for (size_t i = 0; i < own.size(); ++i) append(cuts[i], own[i]);
        }
        for (auto &cut : cuts) {
            hurry();
            cut = union_ex(cut);
        }
        for (const auto &[mesh, matrix] : check.holes) {
            hurry();
            TriangleMesh hole(*mesh);
            hole.transform(matrix, true);
            const auto own = slice_mesh_ex(hole.its, heights, hurry);
            for (size_t i = 0; i < own.size(); ++i)
                if (!own[i].empty()) cuts[i] = diff_ex(cuts[i], own[i]);
        }
        double total    = 0;
        Json   floating = Json::array();
        std::vector<ExPolygons> loose(cuts.size()); // what sticks out too far at each cut
        // On a slope that is a narrow strip at every cut, so only leave out what is much narrower than the allowed step.
        const float             sliver = float(scale_(std::min(0.2, 0.12 * step / slope)));
        for (size_t i = 1; i < cuts.size(); ++i) {
            hurry();
            loose[i] = opening_ex(diff_ex(cuts[i], offset_ex(cuts[i - 1], float(scale_(step / slope)))), sliver);
            total += area_of(loose[i]);
            for (const auto &island : cuts[i]) {
                if (floating.size() >= 3) break;
                hurry();
                if (island.area() * mm2 > 0.2 && intersection_ex(ExPolygons{island}, cuts[i - 1]).empty()) floating.push_back(rounded(heights[i]));
            }
        }
        double contact = 0;
        for (const auto &region : cuts[0]) contact += region.area() * mm2;
        Json row = {{"bed_contact_mm2", rounded(contact)}, {"overhang_mm2", rounded(total)}, {"overhangs", Json::array()}, {"starts_in_air_at_mm", floating}};
        // Sorting them into separate places can take much longer, so it has its own limit. The rest is known already.
        try {
            const std::uint64_t until = assistant_ticks() + 600;
            check.overhangs = separate_overhangs(cuts, loose, heights, float(scale_(step / slope + 0.5)), [until] { if (assistant_ticks() > until) throw TooSlow(); }, check.left_out);
        } catch (const TooSlow &) {
            check.overhangs.clear();
            row["overhangs_not_listed"] = true;
        }
        if (check.left_out) row["smaller_overhangs_not_listed"] = check.left_out;
        for (const auto &overhang : check.overhangs) {
            const auto extent = get_extents(overhang.outline);
            row["overhangs"].push_back({{"index", row["overhangs"].size()}, {"mm2", rounded(overhang.area)}, {"from_mm", rounded(overhang.from)}, {"to_mm", rounded(overhang.to)},
                {"x_mm", rounded(unscale<double>(extent.center().x()) - box.center().x())}, {"y_mm", rounded(unscale<double>(extent.center().y()) - box.center().y())},
                {"size_mm", {rounded(unscale<double>(extent.size().x())), rounded(unscale<double>(extent.size().y()))}},
                {"below", overhang.on_model ? "model" : "plate"}, {"gap_mm", rounded(overhang.gap)}});
        }
        return row;
    }
    // Overhangs of cuts that follow each other and lie side by side are one surface. The largest come first.
    static std::vector<Overhang> separate_overhangs(const std::vector<ExPolygons> &cuts, const std::vector<ExPolygons> &loose, const std::vector<float> &heights, float reach, const std::function<void()> &hurry, int &left_out)
    {
        struct Surface { Overhang overhang; ExPolygons last, now; BoundingBox box; size_t cut; };
        std::vector<Surface> surfaces;
        for (size_t i = 1; i < cuts.size(); ++i)
            for (const auto &rest : loose[i]) {
                const double area = area_of({rest});
                if (area < 0.2) continue;
                hurry();
                const ExPolygons  near_by = offset_ex(rest, reach);
                const BoundingBox box     = get_extents(near_by);
                Surface           found{{{{heights[i - 1], heights[i], {rest}}}, {}, heights[i - 1], heights[i], area}, {}, {rest}, get_extents(rest), i};
                surfaces.erase(std::remove_if(surfaces.begin(), surfaces.end(), [&](Surface &other) {
                    const auto &edge = other.cut == i ? other.last : other.now;
                    if (other.cut + 2 < i || edge.empty() || !other.box.overlap(box) || intersection_ex(near_by, edge).empty()) return false;
                    append(found.overhang.levels, std::move(other.overhang.levels));
                    found.overhang.from = std::min(found.overhang.from, other.overhang.from);
                    found.overhang.area += other.overhang.area;
                    append(found.last, edge);
                    if (other.cut == i) append(found.now, std::move(other.now));
                    found.box.merge(other.box);
                    return true;
                }), surfaces.end());
                surfaces.push_back(std::move(found));
            }
        surfaces.erase(std::remove_if(surfaces.begin(), surfaces.end(), [](const Surface &surface) { return surface.overhang.area < 1; }), surfaces.end());
        std::sort(surfaces.begin(), surfaces.end(), [](const Surface &a, const Surface &b) { return a.overhang.area > b.overhang.area; });
        left_out = std::max(0, int(surfaces.size()) - 12);
        if (left_out) surfaces.resize(12);
        std::vector<Overhang> overhangs;
        for (auto &surface : surfaces) {
            Overhang &overhang = surface.overhang;
            // One outline for each height.
            std::map<double, Overhang::Level> levels;
            for (auto &level : overhang.levels) {
                auto &own = levels.emplace(level.from, Overhang::Level{level.from, level.to, {}}).first->second;
                append(own.outline, std::move(level.outline));
            }
            overhang.levels.clear();
            for (auto &entry : levels) {
                append(overhang.outline, entry.second.outline);
                overhang.levels.push_back(std::move(entry.second));
            }
            hurry();
            overhang.outline = union_ex(overhang.outline);
            // What a support would stand on, and how far below that is.
            double     under = -1;
            ExPolygons open  = overhang.outline; // not covered yet
            for (size_t i = heights.size(); i-- > 0 && under < 0;) {
                if (heights[i] >= overhang.from - 0.01) continue;
                hurry();
                open = diff_ex(open, cuts[i]);
                if (area_of(open) < 0.6 * area_of(overhang.outline)) under = heights[i];
            }
            overhang.on_model = under >= 0;
            overhang.gap      = overhang.from - std::max(under, 0.);
            overhangs.push_back(std::move(overhang));
        }
        return overhangs;
    }
    static double area_of(const ExPolygons &shapes)
    {
        double total = 0;
        for (const auto &shape : shapes) total += shape.area() * SCALING_FACTOR * SCALING_FACTOR;
        return total;
    }

    // A block around an overhang, in the coordinates of the object. Bambu Studio leaves out support inside a
    // blocker and adds it inside an enforcer.
    // moved: how far the measured place was from where place_of() puts it now.
    static TriangleMesh support_block(const ModelObject &object, const Overhang &overhang, bool blocks, const Vec3d &moved)
    {
        // Every level gets its own layer, so a block along a slope leaves out what is above or below it.
        const double         margin = 0.5;
        TriangleMesh         mesh;
        for (const auto &level : overhang.levels) {
            const auto outline = union_ex(expolygons_simplify(offset_ex(level.outline, float(scale_(blocks ? 1. : 0.4))), scale_(0.05)));
            indexed_triangle_set shape = Emboss::polygons2model(outline, Emboss::ProjectZ((level.to - level.from + 2 * margin) / SCALING_FACTOR));
            if (its_volume(shape) < 0) its_flip_triangles(shape);
            TriangleMesh layer(std::move(shape));
            layer.transform(Transform3d(Eigen::Translation3d(0, 0, level.from - margin) * Eigen::Scaling(SCALING_FACTOR)));
            mesh.merge(layer);
        }
        mesh.transform(place_of(object).inverse() * Eigen::Translation3d(moved), true);
        return mesh;
    }
    // Whether an enforcer reaches into an overhang. Bambu Studio lets those win from a blocker.
    static bool covers(const ModelObject &object, const ModelVolume &enforcer, const Overhang &overhang)
    {
        TriangleMesh mesh(enforcer.mesh());
        mesh.transform(place_of(object) * enforcer.get_matrix(), true);
        std::vector<float> heights;
        for (const auto &level : overhang.levels) heights.push_back(float((level.from + level.to) / 2));
        const auto shapes = slice_mesh_ex(mesh.its, heights);
        for (size_t i = 0; i < shapes.size(); ++i) {
            // A small enforcer under a large overhang counts, one that only touches the edge does not.
            const double shared = area_of(intersection_ex(shapes[i], overhang.levels[i].outline));
            if (shared > 5 || shared > 0.1 * area_of(overhang.levels[i].outline) || (shared > 0 && shared > 0.25 * area_of(shapes[i]))) return true;
        }
        return false;
    }
    // Settings of an object that the assistant changed along with its support, to put them back together with it.
    // They belong to the blockers and enforcers that came along: without those, also after undo, it says nothing.
    struct SupportChange
    {
        struct Value { std::string key; bool own; std::string before, after; }; // own: the object had a value of its own
        std::vector<Value> values;
        std::set<size_t>   volumes;
    };
    static std::map<size_t, std::vector<SupportChange>> &support_changes() // by object id
    {
        static std::map<size_t, std::vector<SupportChange>> changes;
        return changes;
    }
    static SupportChange *support_change(const ModelObject &object)
    {
        auto &all = support_changes()[object.id().id];
        const auto found = std::find_if(all.rbegin(), all.rend(), [&object](const SupportChange &change) {
            return std::any_of(object.volumes.begin(), object.volumes.end(), [&change](const ModelVolume *volume) { return change.volumes.count(volume->id().id) > 0; }); });
        return found == all.rend() ? nullptr : &*found;
    }
    // A copy or a piece has blockers and enforcers of its own.
    static void inherit_support_change(const SupportChange &origin, const ModelObject &object)
    {
        SupportChange change{origin.values, {}};
        for (const auto volume : object.volumes)
            if (steers_support(volume)) change.volumes.insert(volume->id().id);
        if (!change.volumes.empty()) support_changes()[object.id().id].push_back(change);
    }
    static bool still_so(const ModelObject &object, const SupportChange::Value &value) { return object.config.has(value.key) && object.config.opt_serialize(value.key) == value.after; }

    // ---- Pauses and filament changes at a layer ------------------------------------------------
    // Undo puts the current plate back in the list of plates, but not the number that the model keeps for its layer changes.
    static int sync_plate(Plater *p) { return p->model().curr_plate_index = p->get_partplate_list().get_curr_plate_index(); }
    static CustomGCode::Info layer_changes(Plater *p)
    {
        const auto &plates = p->model().plates_custom_gcodes;
        const auto  found  = plates.find(p->get_partplate_list().get_curr_plate_index());
        return found == plates.end() ? CustomGCode::Info() : found->second;
    }

    static Json capture_layer_changes(Plater *p)
    {
        Json       changes = Json::array();
        const auto items   = layer_changes(p).gcodes;
        const auto tops    = items.empty() ? std::vector<double>() : layer_tops(p);
        for (const auto &item : items) {
            Json row = {{"type", item.type == CustomGCode::PausePrint ? "pause" : item.type == CustomGCode::ToolChange ? "swap" : "other"}};
            if (item.type == CustomGCode::ToolChange) row["slot"] = item.extruder;
            // Named after the layer it comes before, like in a proposal.
            const size_t layer = std::lower_bound(tops.begin(), tops.end(), item.print_z - 0.01) - tops.begin();
            if (layer > 0 && layer < tops.size()) {
                row["before_layer"] = layer + 1;
                row["after_mm"]     = rounded(tops[layer - 1]);
            } else
                row["layer_top_mm"] = rounded(item.print_z);
            changes.push_back(row);
        }
        return changes;
    }

    // The top of every layer of the current plate, from the slice result or else calculated. Empty: not known without slicing.
    static std::vector<double> layer_tops(Plater *p)
    {
        std::vector<double> tops;
        auto plate = p->get_partplate_list().get_curr_plate();
        if (plate->is_slice_result_valid() && !p->is_background_process_slicing() && plate->fff_print()) {
            for (const PrintObject *object : plate->fff_print()->objects())
                for (const Layer *layer : object->layers()) tops.push_back(layer->print_z);
            std::sort(tops.begin(), tops.end());
            tops.erase(std::unique(tops.begin(), tops.end(), [](double a, double b) { return b - a < 0.001; }), tops.end());
        }
        if (!tops.empty()) return tops;
        double height = 0;
        for (size_t i = 0; i < p->model().objects.size(); ++i) {
            const auto object = p->model().objects[i];
            double     own    = 0; // of what is printed on this plate
            for (size_t k = 0; object->printable && k < object->instances.size(); ++k)
                if (object->instances[k]->printable && plate->contain_instance(int(i), int(k))) own = std::max(own, object->instance_bounding_box(k).max.z());
            if (own <= 0) continue;
            if (object->config.has("layer_height") || object->config.has("raft_layers") || !object->layer_height_profile.empty() || !object->layer_config_ranges.empty()) return {};
            height = std::max(height, own);
        }
        const double layer = print_config().opt_float("layer_height"), first = print_config().opt_float("initial_layer_print_height");
        if (print_config().opt_int("raft_layers") > 0 || layer < 0.01) return {};
        for (double top = first; top < height + layer / 2 && tops.size() < 20000; top += layer) tops.push_back(top);
        return tops;
    }

    static void set_layer_changes(Plater *p, int plate, const CustomGCode::Info &info)
    {
        p->model().plates_custom_gcodes[plate] = info;
        if (auto changed = p->get_partplate_list().get_plate(plate)) changed->update_slice_result_valid_state(false);
        p->set_plater_dirty(true);
        wxGetApp().mainframe->update_slice_print_status(MainFrame::SlicePrintEventType::eEventSliceUpdate, true, false);
        p->update();
    }

    static std::vector<ObjectLook> look(Plater *p)
    {
        std::vector<ObjectLook> objects;
        for (const auto object : p->model().objects) {
            objects.push_back({object->id().id, {}});
            for (size_t j = 0; j < object->volumes.size(); ++j) {
                const auto  v     = object->volumes[j];
                const Vec3d local = v->get_matrix() * v->mesh().bounding_box().center();
                objects.back().second.push_back({v->name, v->is_model_part(), slot_of(*object, *v), v->mesh().facets_count(), v->mmu_segmentation_facets.get_data().second,
                                                 object->instances.empty() ? local : Vec3d(object->instances.front()->get_matrix() * local)});
            }
        }
        return objects;
    }

    // Volume ids are no use here: Bambu Studio renews the id of the last part and moves its transform
    // to the object. The height is left out because the object is put back on the bed.
    static bool same_look(const std::vector<ObjectLook> &a, const std::vector<ObjectLook> &b)
    {
        auto same_part = [](const PartLook &x, const PartLook &y) {
            return x.name == y.name && x.solid == y.solid && x.slot == y.slot && x.facets == y.facets && x.painted == y.painted &&
                   std::abs(x.center.x() - y.center.x()) < 0.01 && std::abs(x.center.y() - y.center.y()) < 0.01;
        };
        return std::equal(a.begin(), a.end(), b.begin(), b.end(), [&](const ObjectLook &x, const ObjectLook &y) {
            return x.first == y.first && std::equal(x.second.begin(), x.second.end(), y.second.begin(), y.second.end(), same_part);
        });
    }

    // The step Plater::undo() would take back. Like there, a changed selection does not count as a step.
    static size_t next_undo(Plater *p)
    {
        const auto &stack = p->undo_redo_stack_main();
        const auto &steps = stack.snapshots();
        auto        step  = std::lower_bound(steps.begin(), steps.end(), UndoRedo::Snapshot(stack.active_snapshot_time()));
        while (step != steps.begin())
            if (--step != steps.begin() && UndoRedo::snapshot_modifies_project(*step)) return step->timestamp;
        return 0;
    }

    // Whether changes can be made now. Changes to the model need the main undo stack of the prepare view: an
    // open tool can have its own temporary stack, which would swallow our undo step.
    static bool can_edit(Plater *p, bool model)
    {
        if (!p || loading(p) || p->is_background_process_slicing() || p->is_any_job_running() || p->is_assemble_undo_stack_active()) return false;
        if (!model) return true;
        if (!p->is_view3D_shown()) return false;
        const auto gizmo = p->get_view3D_canvas3D()->get_gizmos_manager().get_current();
        return !gizmo || !gizmo->wants_enter_leave_snapshots();
    }

    // ---- Settings -----------------------------------------------------------------------------
    // The process settings the assistant can see and change. Left out on purpose: scripts, G-code, file
    // names and everything about the printer itself.
    static const std::vector<std::string> &setting_keys()
    {
        static const std::vector<std::string> keys = [] {
            auto all = main_setting_keys();
            append(all, more_setting_keys());
            append(all, rare_setting_keys());
            return all;
        }();
        return keys;
    }
    // What the menus of an object, a part and a height range offer besides these. The provider only gets their value.
    static const std::vector<std::string> &rare_setting_keys()
    {
        static const std::vector<std::string> keys = [] {
            std::vector<std::string> rare, known = main_setting_keys();
            append(known, more_setting_keys());
            for (const auto *settings : {&SettingsFactory::PART_CATEGORY_SETTINGS, &SettingsFactory::OBJECT_CATEGORY_SETTINGS})
                for (const auto &[category, options] : *settings)
                    for (const auto &option : options)
                        if (print_config_def.get(option.name) && std::find(known.begin(), known.end(), option.name) == known.end()) {
                            rare.push_back(option.name);
                            known.push_back(option.name);
                        }
            return rare;
        }();
        return keys;
    }
    static const std::vector<std::string> &main_setting_keys()
    {
        static const std::vector<std::string> keys = {
            "layer_height", "initial_layer_print_height", "wall_loops", "wall_generator", "wall_sequence", "seam_position", "only_one_wall_top",
            "detect_thin_wall", "top_shell_layers", "bottom_shell_layers", "sparse_infill_density", "sparse_infill_pattern", "top_surface_pattern",
            "bottom_surface_pattern", "infill_direction", "ironing_type", "fuzzy_skin", "xy_hole_compensation", "xy_contour_compensation",
            "elefant_foot_compensation", "enable_support", "support_type", "support_style", "support_threshold_angle", "support_on_build_plate_only",
            "support_top_z_distance", "support_object_xy_distance", "support_interface_top_layers", "brim_type", "brim_width", "brim_object_gap",
            "raft_layers", "skirt_loops", "enable_prime_tower", "prime_tower_width", "flush_into_infill", "flush_into_support", "spiral_mode",
            "print_sequence", "outer_wall_speed", "inner_wall_speed", "sparse_infill_speed", "internal_solid_infill_speed", "top_surface_speed",
            "initial_layer_speed", "bridge_speed", "travel_speed", "default_acceleration", "outer_wall_acceleration", "reduce_crossing_wall", "enable_arc_fitting"};
        return keys;
    }
    // Needed less often. In a very large project the provider does not get these.
    static const std::vector<std::string> &more_setting_keys()
    {
        static const std::vector<std::string> keys = {
            "top_shell_thickness", "bottom_shell_thickness", "ensure_vertical_shell_thickness", "internal_solid_infill_pattern", "infill_wall_overlap",
            "infill_combination", "minimum_sparse_infill_area", "is_infill_first", "fill_multiline", "bridge_flow", "thick_bridges", "bridge_no_support",
            "max_bridge_length", "ironing_flow", "ironing_speed", "ironing_spacing", "fuzzy_skin_thickness", "fuzzy_skin_point_distance", "line_width",
            "initial_layer_line_width", "outer_wall_line_width", "inner_wall_line_width", "top_surface_line_width", "sparse_infill_line_width",
            "internal_solid_infill_line_width", "support_line_width", "support_base_pattern", "support_base_pattern_spacing", "support_interface_bottom_layers",
            "support_interface_pattern", "support_interface_spacing", "support_bottom_z_distance", "support_object_first_layer_gap", "support_expansion",
            "support_remove_small_overhang", "support_critical_regions_only", "support_speed", "support_interface_speed", "support_filament",
            "support_interface_filament", "tree_support_branch_angle", "tree_support_branch_diameter", "tree_support_branch_distance", "tree_support_wall_count",
            "independent_support_layer_height", "raft_contact_distance", "raft_first_layer_density", "skirt_distance", "skirt_height", "prime_tower_brim_width",
            "flush_into_objects", "gap_infill_speed", "initial_layer_infill_speed", "small_perimeter_speed", "enable_overhang_speed",
            "initial_layer_acceleration", "inner_wall_acceleration", "top_surface_acceleration", "seam_gap", "detect_overhang_wall",
            "only_one_wall_first_layer", "initial_layer_flow_ratio", "resolution", "timelapse_type", "interface_shells", "precise_outer_wall",
            "alternate_extra_wall", "embedding_wall_into_infill"};
        return keys;
    }

    // The settings of a filament itself. They belong to its profile, so to every slot that uses that profile.
    static std::vector<std::string> filament_keys(Plater *p)
    {
        std::vector<std::string> keys = {
            "nozzle_temperature_initial_layer", "nozzle_temperature", "filament_flow_ratio", "filament_max_volumetric_speed", "fan_min_speed", "fan_max_speed",
            "overhang_fan_speed", "enable_overhang_bridge_fan", "additional_cooling_fan_speed", "slow_down_for_layer_cooling", "slow_down_min_speed",
            "filament_shrink", "filament_cost"};
        // Only the temperatures of the plate in use, because every type has its own.
        const auto &types = print_config_def.get("curr_bed_type")->enum_values;
        const auto  found = std::find(types.begin(), types.end(), bed_type(p));
        const auto  type  = found == types.end() ? btDefault : BedType(found - types.begin() + 1);
        for (const std::string &key : {get_bed_temp_1st_layer_key(type), get_bed_temp_key(type)})
            if (!key.empty()) keys.push_back(key);
        if (const auto chamber = wxGetApp().preset_bundle->printers.get_edited_preset().config.option<ConfigOptionBool>("support_chamber_temp_control"); chamber && chamber->value) keys.push_back("chamber_temperatures");
        return keys;
    }
    static bool is_temperature(const std::string &key) { return key.find("temp") != std::string::npos; }

    // The profile in this slot, with the changes that were not saved yet.
    static const Preset *filament_profile(int slot)
    {
        const auto bundle = wxGetApp().preset_bundle;
        return slot >= 1 && size_t(slot) <= bundle->filament_presets.size() ? bundle->filaments.find_preset(bundle->filament_presets[slot - 1]) : nullptr;
    }

    // Between which values a setting of a filament can go without risk. The nozzle stays within what the filament
    // is made for, and a bed that is much hotter than its profile says would soften the print.
    static std::pair<double, double> safe_range(const Preset &profile, const std::string &key)
    {
        const auto *def = print_config_def.get(key);
        double      low = def->min, high = def->max;
        const auto  saved = wxGetApp().preset_bundle->filaments.find_preset(profile.name, false, true);
        const auto &before = saved ? saved->config : profile.config;
        auto        highest = [](const ConfigOption *option) {
            double value = 0;
            if (const auto floats = dynamic_cast<const ConfigOptionVector<double> *>(option))
                for (double one : floats->values) value = std::max(value, std::isnan(one) ? 0. : one);
            if (const auto ints = dynamic_cast<const ConfigOptionInts *>(option))
                for (int one : ints->values) value = std::max(value, one == ConfigOptionIntsNullable::nil_value() ? 0. : double(one));
            return value;
        };
        auto lowest = [](const ConfigOption *option) { // of what has a value
            double value = 0;
            if (const auto floats = dynamic_cast<const ConfigOptionVector<double> *>(option))
                for (double one : floats->values)
                    if (one > 0 && (value == 0 || one < value)) value = one;
            return value;
        };
        if (key.rfind("nozzle_temperature", 0) == 0) {
            const double from = highest(profile.config.option("nozzle_temperature_range_low")), to = highest(profile.config.option("nozzle_temperature_range_high"));
            const double usual = highest(before.option(key));
            std::tie(low, high) = from > 0 && to >= from ? std::pair(from, to) : std::pair(std::max(low, usual - 15), std::min(high, usual + 15));
        } else if (is_temperature(key)) {
            const double usual = highest(before.option(key));
            // 0 means that the filament does not suit this plate, or that the chamber is not heated.
            low  = usual > 0 ? std::max(low, usual - 25) : 0;
            high = usual > 0 ? std::min(high, usual + 15) : 0;
            // The settings page guards this limit of the printer as well, see Tab::on_value_change().
            const auto   bundle = wxGetApp().preset_bundle;
            const double limit  = key.find("_plate_temp") != std::string::npos ? DevPrinterConfigUtil::get_bed_temperature_limit(bundle->printers.get_edited_preset().get_printer_type(bundle)) : 0;
            if (limit > 0) std::tie(low, high) = std::pair(std::min(low, limit), std::min(high, limit));
        } else if (key == "filament_max_volumetric_speed") // below 0.5 Bambu Studio changes it itself
            std::tie(low, high) = std::pair(0.5, std::min(high, std::max(0.5, 1.5 * lowest(before.option(key))))); // every nozzle gets the same value
        else if (key == "filament_flow_ratio")
            std::tie(low, high) = std::pair(0.5, 1.5);
        else if (key == "filament_shrink")
            std::tie(low, high) = std::pair(90., 110.);
        return {low, high};
    }

    static Json capture_filament_settings(Plater *p)
    {
        Json       rows   = Json::array();
        const auto bundle = wxGetApp().preset_bundle;
        const auto keys   = filament_keys(p);
        for (size_t i = 0; i < bundle->filament_presets.size(); ++i) {
            const auto &name = bundle->filament_presets[i];
            const auto  same = std::find_if(rows.begin(), rows.end(), [&name](const Json &row) { return row["profile"] == name; });
            if (same != rows.end()) {
                (*same)["slots"].push_back(i + 1);
                continue;
            }
            const auto profile = filament_profile(int(i) + 1);
            if (!profile) continue;
            Json row = {{"profile", name}, {"slots", {i + 1}}, {"settings", Json::object()}};
            for (const auto &key : keys) {
                const auto *def = print_config_def.get(key);
                if (!def || !profile->config.has(key)) continue;
                Json one = {{"name", utf(setting_name(key))}, {"value", short_value(profile->config.opt_serialize(key))}};
                if (base_type(*def) != coBool) {
                    const auto [low, high] = safe_range(*profile, key);
                    if (low > ConfigOptionDef::min_default) one["min"] = low;
                    if (high < ConfigOptionDef::max_default) one["max"] = high;
                    if (!def->sidetext.empty()) one["unit"] = def->sidetext;
                }
                row["settings"][key] = one;
            }
            rows.push_back(row);
        }
        return rows;
    }

    // ---- Print log ----------------------------------------------------------------------------
    // The print as the project has it now: printer, plate, the filaments in use with their settings, and the main
    // print settings together with those the user changed. AssistantLog checks the result.
    static Json log_entry(Plater *p, const std::string &outcome, const std::string &note, std::int64_t id)
    {
        const auto  bundle  = wxGetApp().preset_bundle;
        const auto &printer = bundle->printers.get_edited_preset();
        Json entry = {{"id", id}, {"date", utf(wxDateTime::Now().FormatISODate())}, {"outcome", outcome}, {"note", note}, {"project", utf(p->get_project_name())},
                      {"printer", printer.name}, {"model", printer.config.has("printer_model") ? printer.config.opt_string("printer_model") : std::string()},
                      {"plate_type", bed_type(p)}, {"process", bundle->prints.get_edited_preset().name}, {"filaments", Json::array()}, {"settings", Json::object()}};
        const auto colors = p->get_extruder_colors_from_plater_config();
        for (const int slot : log_slots(p)) {
            const auto profile = filament_profile(slot);
            if (!profile) continue;
            Json row = {{"name", profile->name}, {"slot", slot}, {"color", size_t(slot) <= colors.size() ? colors[slot - 1] : std::string()}, {"settings", Json::object()}};
            for (const auto &key : filament_keys(p))
                if (profile->config.has(key)) row["settings"][key] = short_value(profile->config.opt_serialize(key));
            entry["filaments"].push_back(row);
        }
        static const std::vector<std::string> main = {"layer_height", "initial_layer_print_height", "wall_loops", "top_shell_layers", "bottom_shell_layers",
                                                      "sparse_infill_density", "sparse_infill_pattern", "enable_support", "support_type", "brim_type",
                                                      "outer_wall_speed", "inner_wall_speed", "sparse_infill_speed", "initial_layer_speed"};
        const auto &config = print_config();
        const auto &saved  = bundle->prints.get_selected_preset().config;
        for (const auto &key : main)
            if (config.has(key)) entry["settings"][key] = short_value(config.opt_serialize(key));
        for (const auto &key : setting_keys())
            if (entry["settings"].size() < 40 && !entry["settings"].contains(key) && saved.has(key) && config.has(key) && *saved.option(key) != *config.option(key))
                entry["settings"][key] = short_value(config.opt_serialize(key));
        return entry;
    }
    // The filaments of a print on the current plate: after slicing those that it uses, before that those of its parts,
    // painted colours and the filaments of the support included.
    static std::set<int> log_slots(Plater *p)
    {
        std::set<int> slots;
        auto          plate = p->get_partplate_list().get_curr_plate();
        if (!plate) return {1};
        if (!p->is_background_process_slicing() && plate->is_slice_result_valid() && plate->get_slice_result())
            for (const auto &[slot, volume] : plate->get_slice_result()->print_statistics.total_volumes_per_extruder)
                if (volume > 0) slots.insert(int(slot) + 1);
        if (slots.empty()) {
            const auto &objects = p->model().objects;
            bool        support = false;
            for (size_t i = 0; i < objects.size(); ++i) {
                bool here = false;
                for (size_t k = 0; k < objects[i]->instances.size() && !here; ++k) here = plate->contain_instance(int(i), int(k));
                if (!here) continue;
                for (const auto volume : objects[i]->volumes) {
                    if (!volume->is_model_part()) continue;
                    slots.insert(std::max(1, slot_of(*objects[i], *volume)));
                    for (const int used : volume->get_extruders(GlobalFeatureFilaments{})) // painted colours
                        if (used > 0) slots.insert(used);
                }
                support |= objects[i]->config.has("enable_support") ? objects[i]->config.get().opt_bool("enable_support") : print_config().opt_bool("enable_support");
            }
            // 0 means the filament of the object itself.
            if (support)
                for (const char *key : {"support_filament", "support_interface_filament"})
                    if (print_config().has(key) && print_config().opt_int(key) > 0) slots.insert(print_config().opt_int(key));
        }
        if (slots.empty()) slots.insert(1);
        return slots;
    }
    // A short line for the user, such as "Layer height: 0.2 mm, Wall loops: 3, Nozzle: 220 °C".
    static std::string log_summary(const Json &entry)
    {
        wxString line;
        auto     add = [&line](const std::string &key, const Json &value) {
            if (!value.is_string() || !print_config_def.get(key)) return;
            line += (line.empty() ? "" : ", ") + setting_name(key) + ": " + shown_value(key, value.get<std::string>());
        };
        for (const char *key : {"layer_height", "wall_loops", "sparse_infill_density", "enable_support", "brim_type"})
            if (entry["settings"].contains(key)) add(key, entry["settings"][key]);
        if (!entry["filaments"].empty() && entry["filaments"][0]["settings"].contains("nozzle_temperature"))
            add("nozzle_temperature", entry["filaments"][0]["settings"]["nozzle_temperature"]);
        return utf(line);
    }

    static DynamicPrintConfig &print_config() { return wxGetApp().preset_bundle->prints.get_edited_preset().config; }
    static ConfigOptionType    base_type(const ConfigOptionDef &def) { return ConfigOptionType(def.type & ~coVectorType); }

    static bool per_object(const std::string &key)
    {
        static const std::vector<std::string> keys = SettingsFactory::get_options(false);
        return key != "spiral_mode" && std::find(keys.begin(), keys.end(), key) != keys.end();
    }

    // Settings that a part or a modifier can have for itself.
    static bool per_part(const std::string &key)
    {
        static const std::vector<std::string> keys = SettingsFactory::get_options(true);
        return key != "layer_height" && key != "spiral_mode" && std::find(keys.begin(), keys.end(), key) != keys.end();
    }

    // Settings that can be different between two heights of an object.
    static bool per_range(const std::string &key)
    {
        static const std::vector<std::string> keys = PrintRegionConfig::defaults().keys();
        return key == "layer_height" || std::find(keys.begin(), keys.end(), key) != keys.end();
    }
    // The layer heights that the nozzle can print.
    static std::pair<double, double> layer_height_limits()
    {
        const auto &printer = wxGetApp().preset_bundle->printers.get_edited_preset().config;
        auto first = [&printer](const char *key, double other) { // these can be nullable
            const auto option = dynamic_cast<const ConfigOptionVector<double> *>(printer.option(key));
            return option && !option->values.empty() && option->values.front() > 0 ? option->values.front() : other;
        };
        return {first("min_layer_height", 0.07), first("max_layer_height", 0.75 * first("nozzle_diameter", 0.4))};
    }

    // Gives an object a setting between two heights, or without a key takes away what it has there. Existing
    // ranges are split where they overlap, because they cannot.
    static void set_range(ModelObject &object, double from, double to, const std::string &key, const std::string &value, const DynamicPrintConfig &usual)
    {
        const double         least = 0.05; // less is a rounding difference
        t_layer_config_ranges now;
        auto                  add = [&](double low, double high, const ModelConfig &config) { if (high - low > least) now[{low, high}].assign_config(config); };
        double                next = from;
        auto                  fill = [&](double low, double high, const ModelConfig *old) {
            if (key.empty()) return;
            ModelConfig config;
            if (old) config.assign_config(*old);
            else config.assign_config(usual);
            std::unique_ptr<ConfigOption> option(print_config().option(key)->clone());
            option->deserialize(value);
            config.set_key_value(key, option.release());
            add(low, high, config);
        };
        for (const auto &[range, config] : object.layer_config_ranges) {
            const double low = std::max(from, range.first), high = std::min(to, range.second);
            ModelConfig own; // a file of another program can miss what Bambu Studio always expects
            own.assign_config(usual);
            own.apply(config.get(), true);
            if (high - low <= least) { add(range.first, range.second, own); continue; }
            add(range.first, low, own);
            fill(next, low, nullptr);
            fill(low, high, &own);
            add(high, range.second, own);
            next = high;
        }
        fill(next, to, nullptr);
        object.layer_config_ranges.clear();
        for (const auto &[range, config] : now) object.layer_config_ranges[range].assign_config(config);
    }

    // "200,200" (one value for each nozzle or variant) reads as "200".
    static std::string short_value(const std::string &value)
    {
        const std::string first = value.substr(0, value.find(','));
        std::istringstream all(value);
        for (std::string one; std::getline(all, one, ',');)
            if (one != first) return value;
        return first;
    }

    // As the settings page shows it, for example "30%", "Gyroid" or "on".
    static wxString shown_value(const std::string &key, const std::string &stored)
    {
        const auto       *def   = print_config_def.get(key);
        const std::string value = short_value(stored);
        if (!def) return utf(value);
        if (base_type(*def) == coBool && (value == "0" || value == "1")) return value == "1" ? _L("on") : _L("off");
        const auto option = std::find(def->enum_values.begin(), def->enum_values.end(), value);
        if (base_type(*def) == coEnum && option != def->enum_values.end() && def->enum_labels.size() == def->enum_values.size())
            return _L(def->enum_labels[option - def->enum_values.begin()]);
        const std::string unit = def->sidetext.substr(0, def->sidetext.find(" or "));
        return comma(utf(value)) + (unit.empty() || unit == "%" || value.back() == '%' ? wxString() : " " + _L(unit));
    }
    static wxString setting_name(const std::string &key)
    {
        const auto *def = print_config_def.get(key);
        if (!def) return utf(key);
        // On the settings page the heading tells what these are about.
        static const std::map<std::string, const char *> others = {
            {"fan_min_speed", L("Min fan speed threshold")}, {"fan_max_speed", L("Max fan speed threshold")}, {"additional_cooling_fan_speed", L("Auxiliary part cooling fan")}};
        if (const auto other = others.find(key); other != others.end()) return _L(other->second);
        auto ends = [&key](const std::string &end) { return key.size() > end.size() && key.compare(key.size() - end.size(), end.size(), end) == 0; };
        if (is_temperature(key) && !def->full_label.empty()) return _L(def->full_label);
        if (ends("_line_width")) return _L("Line width") + ": " + _L(def->label);
        if (key.rfind("overhang_", 0) == 0 && ends("_speed")) return _L("Overhang speed") + ": " + _L(def->label);
        if (ends("_acceleration")) return _L("Acceleration") + ": " + _L(def->label);
        return _L(def->label);
    }

    static bool loading(const Plater *p) { return p->is_loading_project() || assistant_project_loads > 0; }

    // With nozzles of different sizes Bambu Studio decides about some settings itself, and shows them as Auto.
    static bool follows_nozzles(const std::string &key) { return is_multi_nozzle_auto_option(key) && multi_nozzle_diameter_mode_enabled(wxGetApp().preset_bundle->project_config); }

    static Json capture_settings()
    {
        Json        settings = Json::object();
        const auto &config   = print_config();
        for (const auto &key : setting_keys()) {
            const auto *def = print_config_def.get(key);
            if (!def || !config.has(key) || follows_nozzles(key)) continue;
            const bool rare = std::find(rare_setting_keys().begin(), rare_setting_keys().end(), key) != rare_setting_keys().end();
            Json       row  = {{"value", short_value(config.opt_serialize(key))}};
            if (def->default_value) row["default"] = short_value(def->default_value->serialize()); // of the app, not of the profile: that would change too often
            if (!rare) row["name"] = utf(setting_name(key));
            if (base_type(*def) == coEnum) row["options"] = def->enum_values;
            else if (base_type(*def) != coBool && !rare) {
                if (def->min > ConfigOptionDef::min_default) row["min"] = def->min;
                if (def->max < ConfigOptionDef::max_default) row["max"] = def->max;
                if (!def->sidetext.empty()) row["unit"] = def->sidetext;
            }
            if (per_object(key)) row["per_object"] = true;
            if (per_part(key)) row["per_part"] = true;
            settings[key] = row;
        }
        return settings;
    }

    // Turns the text of a provider into a valid value of this setting, of the project or of a filament. Returns why not.
    static wxString read_setting(const std::string &key, const std::string &text, std::unique_ptr<ConfigOption> &option, const Preset *filament = nullptr)
    {
        const auto         *def     = print_config_def.get(key);
        const ConfigOption *current = filament ? filament->config.option(key) : print_config().option(key);
        if (!def || !current || (!filament && (std::find(setting_keys().begin(), setting_keys().end(), key) == setting_keys().end() || follows_nozzles(key))))
            return wxString::Format(_L("The assistant cannot change the setting %s."), clean(key));
        const wxString refusal = wxString::Format(_L("%s is not a valid value for %s."), clean(text), setting_name(key));
        std::string    value;
        const auto     type = base_type(*def);
        if (type == coBool) {
            if (text == "1" || text == "true") value = "1";
            else if (text == "0" || text == "false") value = "0";
            else return refusal;
        } else if (type == coEnum) {
            if (std::find(def->enum_values.begin(), def->enum_values.end(), text) == def->enum_values.end()) return refusal;
            value = text;
        } else if (type == coInt || type == coFloat || type == coPercent || type == coFloatOrPercent) {
            double number  = 0;
            bool   percent = false;
            if (!parse_assistant_number(text, number, percent)) return refusal;
            if ((percent && type != coPercent && type != coFloatOrPercent) || (type == coInt && number != std::floor(number))) return refusal;
            if (number < def->min || number > def->max) return refusal;
            if ((key == "support_filament" || key == "support_interface_filament") && number > double(wxGetApp().preset_bundle->filament_presets.size())) return _L("That filament is not in the project.");
            if (key == "layer_height" || key == "initial_layer_print_height") {
                auto [low, high] = layer_height_limits();
                if (key != "layer_height") high = wxGetApp().preset_bundle->printers.get_edited_preset().config.opt_float("nozzle_diameter", 0u); // as Print::validate() does
                if (number < low - EPSILON || number > high + EPSILON)
                    return wxString::Format(_L("%s has to stay between %s and %s for %s."), setting_name(key), number_text(low), number_text(high), _L("this nozzle"));
            }
            if (filament) {
                const auto [low, high] = safe_range(*filament, key);
                if (is_temperature(key) && high <= 0) return wxString::Format(_L("%s is not used with this filament, so the assistant does not change it."), setting_name(key));
                if (number < low || number > high)
                    return wxString::Format(_L("%s has to stay between %s and %s for %s."), setting_name(key), number_text(low), number_text(high), clean(filament->name));
            }
            value = float_to_string_decimal_point(number) + (percent || type == coPercent ? "%" : "");
        } else
            return refusal;
        // One value for every nozzle or variant.
        if (const auto *vector = dynamic_cast<const ConfigOptionVectorBase *>(current)) {
            const std::string one = value;
            for (size_t i = 1; i < vector->size(); ++i) value += "," + one;
        }
        option.reset(current->clone());
        try {
            if (option->deserialize(value)) return {};
        } catch (const std::exception &) {
        }
        return refusal;
    }

    // ---- Steps --------------------------------------------------------------------------------
    // One change, and one row in the proposal.
    struct Step
    {
        std::string      type, setting, value; // value: as the settings store it
        int              object = -1, part = -1, slot = 0; // set with a slot: of the filament in it
        std::vector<int> objects;              // to orient, empty: all
        std::vector<size_t> ids;               // of these objects, because removing shifts every index
        std::vector<int> parts;                // of the object, that the step takes together; ids are theirs then
        int              fresh = -1;           // the how manieth part that this proposal adds to the object
        bool             drop = false;         // the setting goes away, so that of the object or the project counts again
        bool             region = false;       // a modifier
        std::optional<Transform3d> pose;       // of mesh in the object: a text keeps its own directions, so it can be changed later
        Vec3d            amount = Vec3d::Zero();
        std::vector<Step> variant;             // settings to try out, for a comparison
        Overhang         overhang;             // to block or to support
        int              axis = 2;             // to cut along, at amount.x() mm from the low side
        std::vector<Vec3d> pins;               // centers on the cut, from the low corner of the object
        double           pin_radius = 0, pin_height = 0;
        std::shared_ptr<TriangleMesh> mesh, base; // to add, in the coordinates of the object; base: the plate below a new text
        int              base_slot = 0;        // the filament of that plate
        std::vector<std::pair<std::shared_ptr<TriangleMesh>, int>> also; // more parts of a new object, each with its filament
        std::shared_ptr<AssistantDrawing::Result> drawing; // a new object, or what an earlier drawing becomes
        Json             pieces;               // what it was made from
        int              times = 1;            // how many of them
        bool             hollow = false;       // takes material away
        bool             careful = false;      // never without asking first
        std::vector<size_t> beside;            // to align with these objects or parts, empty: the plate or the rest of the object
        bool             on_plate = false;     // align with the plate
        Vec3d            size = Vec3d::Zero(); // to scale to in mm, 0: as it is
        bool             even = false;         // all sides along with the ones in size
        std::string      reason;               // the type of the order this step comes with, empty: its own
        bool             back = false;         // a setting as it was before the assistant changed it along with support
        wxString         title, detail;
        Json             filaments = Json::array();
        bool runs_later() const { return type == "orient" || type == "fill" || type == "arrange" || type == "slice" || saves(); }
        // Opens the window of the app to save the project or to export it; the user chooses where.
        bool saves() const { return type == "save" || type == "export"; }
        bool needs_slice() const { return type == "export" && (value == "sliced" || value == "gcode"); }
        bool changes_layers() const { return type == "pause" || type == "swap"; }
        // Outside the undo history of Bambu Studio.
        bool changes_settings() const { return (type == "set" && object < 0) || type == "profile" || type == "color" || type == "bed" || type == "info" || changes_layers(); }
        bool changes_model() const { return type != "slice" && type != "compare" && !saves() && !changes_settings(); }
    };

    // What an export makes, for the user; empty if it is not known.
    static wxString export_kind(const std::string &value)
    {
        return value == "stl" ? _L("All objects as one STL") : value == "stls" ? _L("Each object as its own STL") : value == "3mf" ? _L("Generic 3MF") :
               value == "sliced" ? _L("Sliced file of the current plate") : value == "gcode" ? _L("G-code of the current plate") : wxString();
    }

    static Transform3d around(const Vec3d &center, const Transform3d &change)
    {
        return Eigen::Translation3d(center) * change * Eigen::Translation3d(-center) * Transform3d::Identity();
    }
    static Transform3d transform(const Step &step, const Vec3d &center)
    {
        if (step.type == "move") return Transform3d(Eigen::Translation3d(step.amount));
        if (step.type == "mirror") return around(center, Transform3d(Eigen::Scaling(step.amount)));
        if (step.type == "scale") return around(center, Transform3d(Eigen::Scaling(Vec3d(step.amount / 100.))));
        const Vec3d turn = step.amount * PI / 180.;
        return around(center, Transform3d(Eigen::AngleAxisd(turn.z(), Vec3d::UnitZ()) * Eigen::AngleAxisd(turn.y(), Vec3d::UnitY()) * Eigen::AngleAxisd(turn.x(), Vec3d::UnitX())));
    }
    // The box around some parts as they are on the plate; without parts around everything solid.
    static BoundingBoxf3 box_of(const ModelObject &object, const std::vector<const ModelVolume *> &parts = {}, const Transform3d &change = Transform3d::Identity())
    {
        BoundingBoxf3     box;
        const Transform3d placed = change * (object.instances.empty() ? Transform3d::Identity() : object.instances.front()->get_matrix());
        for (const auto v : object.volumes)
            if (parts.empty() ? v->is_model_part() : std::find(parts.begin(), parts.end(), v) != parts.end()) box.merge(v->mesh().transformed_bounding_box(placed * v->get_matrix()));
        return box;
    }
    // Changes one part, given what should happen to it on the plate.
    static void change_part(const ModelObject &object, ModelVolume &part, const Transform3d &change)
    {
        const Transform3d placed = object.instances.empty() ? Transform3d::Identity() : object.instances.front()->get_matrix();
        part.set_transformation(Geometry::Transformation(Transform3d(placed.inverse() * change * placed * part.get_matrix())));
    }
    // A solid part keeps standing where it stands when its size changes; a hole grows from its middle.
    static Vec3d anchor(const Step &step, const ModelVolume &part, const BoundingBoxf3 &box)
    {
        return step.type == "scale" && part.is_model_part() ? Vec3d(box.center().x(), box.center().y(), box.min.z()) : box.center();
    }

    // The percentages that make something of this size as large as was asked for.
    static Vec3d percentages(const Step &step, const Vec3d &now)
    {
        Vec3d  percent = Vec3d::Constant(100);
        double least   = 0; // the sides that were given have to fit
        for (int axis = 0; axis < 3; ++axis) {
            if (step.size[axis] <= 0 || now[axis] < 0.001) continue;
            percent[axis] = step.size[axis] / now[axis] * 100;
            if (least == 0 || percent[axis] < least) least = percent[axis];
        }
        return step.even && least > 0 ? Vec3d(Vec3d::Constant(least)) : percent;
    }

    // Where things go when they are aligned: one word for each direction that changes.
    static const std::vector<std::string> &align_words()
    {
        static const std::vector<std::string> words = {"center", "x", "y", "left", "right", "front", "back", "top", "bottom", "middle", "on"};
        return words;
    }
    static std::vector<std::string> split_words(const std::string &text)
    {
        std::vector<std::string> words;
        std::istringstream       stream(text);
        for (std::string word; stream >> word;) words.push_back(word);
        return words;
    }
    static bool changes_height(const std::string &word) { return word == "top" || word == "bottom" || word == "middle" || word == "on"; }
    static Vec3d align_shift(const std::string &where, const BoundingBoxf3 &box, const BoundingBoxf3 &beside)
    {
        Vec3d shift = Vec3d::Zero();
        for (const auto &word : split_words(where)) {
            if (word == "center" || word == "x") shift.x() = beside.center().x() - box.center().x();
            if (word == "center" || word == "y") shift.y() = beside.center().y() - box.center().y();
            if (word == "left") shift.x() = beside.min.x() - box.min.x();
            if (word == "right") shift.x() = beside.max.x() - box.max.x();
            if (word == "front") shift.y() = beside.min.y() - box.min.y();
            if (word == "back") shift.y() = beside.max.y() - box.max.y();
            if (word == "bottom") shift.z() = beside.min.z() - box.min.z();
            if (word == "middle") shift.z() = beside.center().z() - box.center().z();
            if (word == "top") shift.z() = beside.max.z() - box.max.z();
            if (word == "on") shift.z() = beside.max.z() - box.min.z();
        }
        return shift;
    }
    // How far each of these has to move for the same space between them. The outermost ones stay, or with a given space the
    // middle of all together.
    static std::vector<double> equal_space(const std::vector<BoundingBoxf3> &boxes, int axis, double space)
    {
        std::vector<size_t> row(boxes.size());
        for (size_t i = 0; i < row.size(); ++i) row[i] = i;
        std::stable_sort(row.begin(), row.end(), [&](size_t a, size_t b) { return boxes[a].center()[axis] < boxes[b].center()[axis]; });
        double sizes = 0, low = boxes[row[0]].min[axis], high = low;
        for (const auto &box : boxes) {
            sizes += box.size()[axis];
            low  = std::min(low, box.min[axis]);
            high = std::max(high, box.max[axis]);
        }
        const double between = double(boxes.size() - 1);
        double       from    = space > 0 ? (low + high - sizes - space * between) / 2 : boxes[row.front()].min[axis];
        if (space <= 0) space = (boxes[row.back()].max[axis] - from - sizes) / between;
        std::vector<double> shifts(boxes.size());
        for (const size_t i : row) {
            shifts[i] = from - boxes[i].min[axis];
            from += boxes[i].size()[axis] + space;
        }
        return shifts;
    }

    static wxString align_text(const std::string &where)
    {
        wxString text;
        auto     add = [&text](const wxString &part) { text += (text.empty() ? "" : ", ") + part; };
        for (const auto &word : split_words(where)) {
            if (word == "center") add(_L("centered"));
            else if (word == "x") add(_L("centered from left to right"));
            else if (word == "y") add(_L("centered from front to back"));
            else if (word == "left") add(_L("left sides in line"));
            else if (word == "right") add(_L("right sides in line"));
            else if (word == "front") add(_L("fronts in line"));
            else if (word == "back") add(_L("backs in line"));
            else if (word == "top") add(_L("tops at the same height"));
            else if (word == "bottom") add(_L("undersides at the same height"));
            else if (word == "middle") add(_L("middles at the same height"));
            else if (word == "on") add(_L("placed on top"));
        }
        return text;
    }

    // For the user, so with a decimal comma.
    static wxString comma(wxString text) { if (!is_decimal_separator_point()) text.Replace(".", ","); return text; }
    static wxString number_text(double value) { return comma(utf(float_to_string_decimal_point(rounded(value)))); }
    static wxString number(double value) { return comma(utf(float_to_string_decimal_point(std::round(value * 10) / 10))); }

    static wxString plate_text(const Step &step, int count)
    {
        if (step.type == "copy") {
            const int copies = int(step.amount.x());
            if (!step.slot) return wxString::Format(copies == 1 ? _L("%d extra copy") : _L("%d extra copies"), copies);
            if (copies == 1) return wxString::Format(_L("1 extra copy, on new plate %d"), step.slot);
            return wxString::Format(_L("%d extra copies, each on its own plate (%d to %d)"), copies, step.slot, step.slot + copies - 1);
        }
        if (step.object < 0) return wxString::Format(step.slot > count ? _L("new plate %d") : _L("plate %d"), step.slot);
        return wxString::Format(step.slot > count ? _L("to new plate %d") : _L("to plate %d"), step.slot);
    }
    // New plates follow the existing ones, also when the user leaves out some of the steps.
    // The first object whose name cannot be that of a file, if there is one.
    static wxString bad_file_name(Plater *p)
    {
        for (const auto object : p->model().objects)
            if (object->name.empty() || Plater::has_illegal_filename_characters(object->name) || object->name.find("..") != std::string::npos ||
                std::any_of(object->name.begin(), object->name.end(), [](unsigned char c) { return c < 0x20; }))
                return object->name.empty() ? wxString("\"\"") : clean(object->name);
        return {};
    }

    // The chosen steps. A setting for a part that is not added after all goes as well, and the others count along.
    static std::vector<Step> chosen_steps(const std::vector<Step> &all, const std::set<int> &chosen)
    {
        // An export of a sliced plate always slices first, which is quick when nothing changed.
        bool sliced = false;
        for (const int i : chosen) sliced |= i >= 0 && size_t(i) < all.size() && all[i].needs_slice();
        std::vector<Step> steps;
        for (size_t i = 0; i < all.size(); ++i) {
            if (!chosen.count(int(i)) && !(sliced && all[i].type == "slice")) continue;
            Step step  = all[i];
            int  place = 0, still = 0;
            bool there = step.fresh < 0;
            for (size_t j = 0; !there && j < all.size(); ++j) {
                if (!adds_part(all[j].type) || all[j].object != step.object) continue;
                if (place++ == step.fresh) {
                    if (!chosen.count(int(j))) break;
                    step.fresh = still;
                    there      = true;
                } else
                    still += chosen.count(int(j)) ? 1 : 0;
            }
            if (there) steps.push_back(step);
        }
        return steps;
    }

    static void renumber_plates(Plater *p, std::vector<Step> &steps)
    {
        const int          count = p->get_partplate_list().get_plate_count();
        std::map<int, int> number;
        for (const auto &step : steps)
            if (step.type == "copy" || step.type == "plate")
                for (int i = 0; i < (step.type == "copy" ? int(step.amount.x()) : 1); ++i)
                    if (step.slot > count) number[step.slot + i] = 0;
        int next = count;
        for (auto &entry : number) entry.second = ++next;
        for (auto &step : steps) {
            if ((step.type != "copy" && step.type != "plate") || step.slot <= count) continue;
            step.slot   = number[step.slot];
            step.detail = plate_text(step, count);
        }
    }

    // ---- Cutting ------------------------------------------------------------------------------
    // The plane of a cut, without the place of the object. Its Z axis points along the axis of the cut.
    static Transform3d cut_plane(const ModelObject &object, int axis, const Vec3d &center)
    {
        const Transform3d turn = axis == 0 ? Geometry::rotation_transform(Vec3d(0, PI / 2, 0)) : axis == 1 ? Geometry::rotation_transform(Vec3d(-PI / 2, 0, 0)) : Transform3d::Identity();
        return Geometry::translation_transform(center - object.instances.front()->get_offset()) * turn;
    }
    static Vec3d cut_center(const BoundingBoxf3 &box, const Step &step)
    {
        Vec3d center = box.center();
        center[step.axis] = box.min[step.axis] + step.amount.x();
        return center;
    }

    // Finds room for one or two pins on the cut. They belong to the low side and stick into the other one.
    static bool place_pins(const ModelObject &object, Step &step)
    {
        const BoundingBoxf3 box    = object.instance_bounding_box(0);
        const Vec3d         center = cut_center(box, step);
        const Transform3d   plane  = cut_plane(object, step.axis, center);
        const Transform3d   view   = plane.inverse() * object.instances.front()->get_transformation().get_matrix_no_offset();
        const std::vector<double> sizes = {4., 3., 2.5, 2., 1.5};
        auto height_of = [](double radius) { return std::max(4., 2 * radius); };
        // Just below the cut, just above it, and up to where the hole ends.
        auto levels_of = [&](double radius) { return std::vector<float>{-0.5f, 0.05f, float(height_of(radius) / 2), float(height_of(radius) + 1)}; };
        std::map<float, ExPolygons> solid, hollow;
        for (double radius : sizes)
            for (float level : levels_of(radius)) solid[level];
        std::vector<float> levels;
        for (const auto &entry : solid) levels.push_back(entry.first);
        for (const auto volume : object.volumes) {
            if (!volume->is_model_part() && !volume->is_negative_volume()) continue;
            TriangleMesh mesh(volume->mesh());
            mesh.transform(view * volume->get_matrix(), true);
            const auto own = slice_mesh_ex(mesh.its, levels);
            for (size_t i = 0; i < own.size(); ++i) append((volume->is_model_part() ? solid : hollow)[levels[i]], own[i]);
        }
        for (auto &[level, shapes] : solid) shapes = diff_ex(union_ex(shapes), hollow[level]);
        for (double radius : sizes) {
            const double height = height_of(radius);
            ExPolygons   room   = solid[-0.5f];
            for (float level : levels_of(radius)) room = intersection_ex(room, solid[level]);
            room = offset_ex(room, -float(scale_(radius + 1.5)));
            Points corners;
            for (const auto &shape : room) append(corners, shape.contour.points);
            if (corners.empty()) continue;
            auto farthest = [&corners](const Point &from) {
                return *std::max_element(corners.begin(), corners.end(), [&from](const Point &a, const Point &b) { return (a - from).cast<double>().squaredNorm() < (b - from).cast<double>().squaredNorm(); });
            };
            const Point middle = get_extents(room).center(), first = farthest(middle), second = farthest(first);
            Points      places = {first, second};
            if ((first - second).cast<double>().norm() < scale_(5 * radius))
                places = {std::any_of(room.begin(), room.end(), [&middle](const ExPolygon &shape) { return shape.contains(middle); }) ? middle : first};
            step.pin_radius = radius;
            step.pin_height = height;
            step.pins.clear();
            for (const Point &place : places)
                step.pins.push_back(plane * Vec3d(unscale<double>(place.x()), unscale<double>(place.y()), 0) + object.instances.front()->get_offset() - box.min);
            return true;
        }
        return false;
    }

    static wxString cancelled() { return _L("Cancelled. Nothing was changed."); }

    // Cuts while the window keeps working, like the cut tool. Returns nothing if that failed or was cancelled.
    static ModelObjectPtrs perform(Plater *p, Cut &cut, std::atomic<bool> &canceled)
    {
        std::atomic<int>       percent{0};
        std::atomic<bool>      finished{false};
        const ModelObjectPtrs *result = nullptr;
        cut.set_progress([&percent](int value, const char *) { percent = value; }, [&canceled]() { return canceled.load(); });
        boost::thread worker([&]() {
            try {
                result = &cut.perform_with_plane();
            } catch (const std::exception &error) {
                BOOST_LOG_TRIVIAL(error) << "AI assistant: the cut failed: " << error.what();
            } catch (...) {
                BOOST_LOG_TRIVIAL(error) << "AI assistant: the cut failed";
            }
            finished = true;
        });
        std::unique_ptr<ProgressDialog> dialog; // only if it takes a while
        for (const std::uint64_t begin = assistant_ticks(); !finished; wxMilliSleep(20)) {
            if (!dialog && assistant_ticks() - begin > 700) {
                dialog = std::make_unique<ProgressDialog>(_L("Cutting model object"), "", 100, wxGetTopLevelParent(p), wxPD_AUTO_HIDE | wxPD_APP_MODAL | wxPD_CAN_ABORT, true);
                dialog->EnableYield(true); // or its button would not work
            }
            if (dialog && !dialog->Update(std::clamp(percent.load(), 0, 99))) canceled = true;
        }
        worker.join();
        cut.set_progress(nullptr, nullptr);
        return result && !canceled && !cut.was_canceled() ? *result : ModelObjectPtrs();
    }

    // Runs something heavy while the window keeps working. Only what it gets may be used in there.
    enum class Outcome { Done, Cancelled, Failed };
    static Outcome in_background(Plater *p, const wxString &title, const std::function<void(const std::function<void()> &check, const std::function<void(int)> &progress)> &work)
    {
        struct Canceled {};
        std::atomic<int>  percent{0};
        std::atomic<bool> finished{false}, canceled{false}, done{false};
        boost::thread worker([&]() {
            try {
                work([&canceled] { if (canceled) throw Canceled(); }, [&percent](int value) { percent = value; });
                done = true;
            } catch (const Canceled &) {
            } catch (const std::exception &error) {
                BOOST_LOG_TRIVIAL(error) << "AI assistant: a calculation failed: " << error.what();
            } catch (...) {
                BOOST_LOG_TRIVIAL(error) << "AI assistant: a calculation failed";
            }
            finished = true;
        });
        std::unique_ptr<ProgressDialog> dialog; // only if it takes a while
        for (const std::uint64_t begin = assistant_ticks(); !finished; wxMilliSleep(20)) {
            if (!dialog && assistant_ticks() - begin > 700) {
                dialog = std::make_unique<ProgressDialog>(title, "", 100, wxGetTopLevelParent(p), wxPD_AUTO_HIDE | wxPD_APP_MODAL | wxPD_CAN_ABORT, true);
                dialog->EnableYield(true); // or its button would not work
            }
            if (dialog && !dialog->Update(std::clamp(percent.load(), 0, 99))) canceled = true;
        }
        worker.join();
        return canceled ? Outcome::Cancelled : done ? Outcome::Done : Outcome::Failed;
    }

    // Replaces an object by its pieces, next to each other. The cuts are along the same axis.
    // Returns what went wrong; then nothing has changed.
    static wxString cut_object(Plater *p, size_t index, std::vector<const Step *> steps)
    {
        const ModelObject  *object = p->model().objects[index];
        const BoundingBoxf3 box    = object->instance_bounding_box(0);
        const int           axis   = steps.front()->axis;
        // From high to low, so what is left keeps its place.
        std::sort(steps.begin(), steps.end(), [](const Step *a, const Step *b) { return a->amount.x() > b->amount.x(); });
        std::vector<std::unique_ptr<Cut>> cuts; // these own the pieces
        ModelObjectPtrs                   pieces;
        std::vector<std::pair<double, double>> heights; // where each piece was in the object, for a cut at a height
        double                            top = box.size().z();
        Model                             scratch;
        const ModelObject                *rest = object;
        CutObjectBase                     id;
        for (const Step *step : steps) {
            const bool  upper = step->value != "lower", lower = step->value != "upper";
            const Vec3d center = cut_center(box, *step);
            ModelObjectCutAttributes attributes = only_if(upper, ModelObjectCutAttribute::KeepUpper) | only_if(lower, ModelObjectCutAttribute::KeepLower);
            if (step->pins.empty()) attributes = attributes | ModelObjectCutAttribute::InvalidateCutInfo;
            else {
                // Like the cut tool: the pins first become parts of the object, and the pieces remember that they belong together.
                ModelObject *whole  = scratch.add_object(*rest);
                Transform3d  turn   = cut_plane(*rest, axis, center);
                turn.translation()  = Vec3d::Zero();
                const Vec3d  along  = Vec3d::Unit(axis);
                for (const Vec3d &pin : step->pins)
                    whole->cut_connectors.emplace_back(box.min + pin - rest->instances.front()->get_offset() + along * step->pin_height / 2, turn, float(step->pin_radius), float(step->pin_height), 0.1f, 0.1f, CutConnectorAttributes());
                whole->cut_id.init();
                whole->cut_id.increase_check_sum(1);
                whole->apply_cut_connectors(_u8L("Connector"));
                rest = whole;
            }
            cuts.push_back(std::make_unique<Cut>(rest, 0, cut_plane(*rest, axis, center), attributes));
            std::atomic<bool>     canceled{false};
            const ModelObjectPtrs halves = perform(p, *cuts.back(), canceled); // the upper one first
            if (canceled) return cancelled();
            // With nothing solid on one side it was no cut.
            const auto solid = std::count_if(halves.begin(), halves.end(), [](const ModelObject *half) {
                return std::any_of(half->volumes.begin(), half->volumes.end(), [](const ModelVolume *volume) { return volume->is_model_part() && !volume->is_cut_connector(); });
            });
            if (halves.size() != size_t(upper) + size_t(lower) || size_t(solid) != halves.size()) return wxString::Format(_L("%s could not be cut."), clean(object->name));
            append(pieces, halves);
            if (upper) heights.emplace_back(step->amount.x(), top);
            if (lower) heights.emplace_back(0, top = step->amount.x());
            if (step != steps.back()) {
                rest = pieces.back();
                pieces.pop_back();
                heights.pop_back();
            }
        }
        // Every piece starts at the bed again, and its settings between two heights go along.
        for (size_t i = 0; axis == 2 && i < pieces.size(); ++i) {
            t_layer_config_ranges own;
            for (const auto &[range, config] : pieces[i]->layer_config_ranges) {
                const double from = std::max(range.first, heights[i].first) - heights[i].first, to = std::min(range.second, heights[i].second) - heights[i].first;
                if (to - from > 0.05) own[{from, to}] = config;
            }
            pieces[i]->layer_config_ranges = own;
        }
        // Without this the pieces would be in each other after they are put on the bed.
        const double count = double(pieces.size()), pin = steps.front()->pins.empty() ? 0 : steps.front()->pin_height;
        struct Way { Vec3d shift; double start; };
        std::vector<Way> ways;
        if (axis == 2) {
            const Vec3d size = box.size() + Vec3d::Constant(5);
            for (const Vec3d &shift : {Vec3d(size.x(), 0, 0), Vec3d(-size.x(), 0, 0), Vec3d(0, size.y(), 0), Vec3d(0, -size.y(), 0)}) ways.push_back({shift, 0});
        } else
            for (double start : {-(count - 1) / 2, 0., 1 - count}) ways.push_back({Vec3d::Unit(axis) * (5 + pin), start}); // the pins come out of their holes
        // The first way that stays on the plate and away from the other objects, or else one of the two.
        auto &plates = p->get_partplate_list();
        const int  home  = plates.find_instance_belongs(int(index), 0);
        const auto bed   = (home >= 0 && home < plates.get_plate_count() ? plates.get_plate(home) : plates.get_curr_plate())->get_build_volume();
        auto worth = [&](const Way &way) {
            bool inside = true, apart = true;
            for (double i = 0; i < count; ++i) {
                BoundingBoxf3 moved = box;
                moved.translate(way.shift * (way.start + i));
                inside &= moved.min.x() >= bed.min.x() && moved.min.y() >= bed.min.y() && moved.max.x() <= bed.max.x() && moved.max.y() <= bed.max.y();
                for (const auto other : p->model().objects)
                    for (size_t k = 0; other != object && k < other->instances.size(); ++k) {
                        const auto its = other->instance_bounding_box(k);
                        apart &= moved.min.x() > its.max.x() || its.min.x() > moved.max.x() || moved.min.y() > its.max.y() || its.min.y() > moved.max.y();
                    }
            }
            return 2 * int(apart) + int(inside);
        };
        const Way way = *std::max_element(ways.begin(), ways.end(), [&](const Way &a, const Way &b) { return worth(a) < worth(b); });
        for (size_t i = 0; i < pieces.size(); ++i) {
            auto instance = pieces[i]->instances.front();
            instance->set_offset(instance->get_offset() + way.shift * (way.start + (count - 1 - double(i))));
            pieces[i]->invalidate_bounding_box();
        }
        p->apply_cut_object_to_model(index, pieces);
        return {};
    }

    // What Bambu Studio does not take along when it splits an object into objects.
    static bool loses(const ModelObject &object)
    {
        return !object.layer_config_ranges.empty() || !object.layer_height_profile.empty() || !object.brim_points.empty() ||
               std::any_of(object.volumes.begin(), object.volumes.end(), [](const ModelVolume *volume) { return !volume->supported_facets.empty() || !volume->seam_facets.empty() || !volume->fuzzy_skin_facets.empty(); });
    }

    static bool same_height(const ModelObject &object, const AssistantDrawing::Result &drawing)
    {
        return std::abs(object.raw_mesh_bounding_box().size().z() - drawing.box.size().z()) < 0.01;
    }

    // The same proposal is looked at again when it is carried out.
    static std::shared_ptr<AssistantDrawing::Result> made(const Json &pieces)
    {
        static std::vector<std::pair<Json, std::shared_ptr<AssistantDrawing::Result>>> recent;
        const auto known = std::find_if(recent.begin(), recent.end(), [&pieces](const auto &one) { return one.first == pieces; });
        if (known != recent.end()) return known->second;
        const wxBusyCursor busy;
        auto drawing = std::make_shared<AssistantDrawing::Result>(AssistantDrawing::build(pieces));
        recent.emplace_back(pieces, drawing);
        // Those of one order stay, up to what an order can hold, as long as they are not too large together.
        auto triangles = [] {
            size_t count = 0;
            for (const auto &one : recent)
                for (const auto &part : one.second->parts) count += part.mesh.facets_count();
            return count;
        };
        while (recent.size() > 40 || (recent.size() > 6 && triangles() > 1000000)) recent.erase(recent.begin());
        return drawing;
    }

    // Which objects do not follow a setting of the whole project, because they keep a value of their own.
    static wxString keep_their_own(Plater *p, const Json &actions, const std::string &key, const std::string &value)
    {
        wxString  names;
        int       count   = 0;
        const auto &objects = p->model().objects;
        for (size_t i = 0; i < objects.size(); ++i) {
            const auto differs = [&](const auto &config) { return config.has(key) && config.opt_serialize(key) != value; };
            const bool varies  = key == "layer_height" && !objects[i]->layer_height_profile.empty(); // wins from the setting
            if (!varies && !differs(objects[i]->config) && std::none_of(objects[i]->layer_config_ranges.begin(), objects[i]->layer_config_ranges.end(), [&](const auto &range) { return differs(range.second); }) &&
                std::none_of(objects[i]->volumes.begin(), objects[i]->volumes.end(), [&](const ModelVolume *volume) { return volume->is_model_part() && differs(volume->config); })) continue;
            const bool told = std::any_of(actions.begin(), actions.end(), [&](const Json &other) { // it gets this value as well, or goes
                const auto about = other["objects"].get<std::vector<int>>();
                return ((other["type"] == "set" && other["setting"] == key) || (other["type"] == "remove" && other["parts"].empty())) && std::find(about.begin(), about.end(), int(i)) != about.end();
            });
            if (!told && ++count <= 3) names += (names.empty() ? "" : ", ") + clean(objects[i]->name);
        }
        if (count > 3) names += wxString::Format(" +%d", count - 3);
        return names.empty() ? names : " (" + wxString::Format(_L("Objects with their own value keep it: %s"), names) + ")";
    }

    // ---- The logo of the user ------------------------------------------------------------------
    // The one that was added last. It belongs to the conversation.
    static std::optional<AssistantLogo::Logo> &logo()
    {
        static std::optional<AssistantLogo::Logo> last;
        return last;
    }

    static bool adds_part(const std::string &type) { return type == "text" || type == "shape" || type == "logo"; }

    // The filament per colour of the logo: below 0 is left out, 0 is that of the object. rest: that of the plate, if given.
    static std::optional<std::vector<int>> logo_slots(const Json &action, int *rest = nullptr)
    {
        if (!logo()) return {};
        const size_t     colours = logo()->colours.size();
        std::vector<int> slots   = action["parts"].get<std::vector<int>>();
        const bool       alone   = action["objects"].empty();
        if (slots.empty()) return std::vector<int>(colours, 0);
        if (alone && slots.size() == colours + 1) {
            if (rest) *rest = slots.back();
            slots.pop_back();
        } else if (slots.size() == 1)
            slots.assign(colours, slots[0]);
        if (slots.size() != colours) return {};
        for (int &slot : slots)
            if (slot == 0) slot = -1;
        return slots;
    }

    static bool is_engraved(const Json &action)
    {
        std::istringstream words(action["setting"].get<std::string>());
        for (std::string word; words >> word;)
            if (word == "engraved") return true;
        return false;
    }

    // How many parts a text, a shape or a logo adds to an object.
    static size_t parts_added(const Json &action)
    {
        const auto slots = action["type"] == "logo" && !is_engraved(action) ? logo_slots(action) : std::nullopt;
        if (!slots) return 1;
        std::set<int> used(slots->begin(), slots->end());
        used.erase(-1);
        return std::max<size_t>(1, used.size());
    }

    // Around a logo on a plate of its own, in mm.
    static double logo_border(const ExPolygons &outline, double by)
    {
        const Vec2d size = unscale(get_extents(outline).size()) * by;
        return std::max(2., 0.15 * std::min(size.x(), size.y()));
    }

    // On a side of an object, or as an object of its own. Every filament gives a part.
    static wxString plan_logo(const Json &action, const ModelObject *object, const std::vector<std::pair<const TriangleMesh *, bool>> &added, const std::function<Step &()> &add)
    {
        using namespace AssistantShapes;
        if (!logo()) return _L("There is no logo in this conversation. Add it as an SVG file first.");
        std::string         side_name;
        bool                sign = false, hole = false, engraved = false;
        std::vector<double> place;
        std::istringstream  words(action["setting"].get<std::string>());
        for (std::string word; words >> word;) {
            double value   = 0;
            bool   percent = false;
            if (word == "sign") sign = true;
            else if (word == "hole") hole = true;
            else if (word == "engraved") engraved = true;
            else if (Side::known(word) && side_name.empty()) side_name = word;
            else if (parse_assistant_number(word, value, percent) && !percent) place.push_back(value);
            else return _L("It is not clear what should be added.");
        }
        if (object ? side_name.empty() || sign || hole || (!place.empty() && place.size() != 2) : !side_name.empty() || !place.empty() || (!sign && (hole || engraved))) return _L("It is not clear where this should go.");
        const Vec3d amount(action["x"], action["y"], action["z"]);
        for (int i = 0; i < 3; ++i)
            if (amount[i] != 0 && (amount[i] < 0.2 || amount[i] > 500)) return wxString::Format(_L("A size has to be between %s and %s mm."), number(0.2), number(500));
        int        plate_slot = 0;
        const auto slots      = logo_slots(action, &plate_slot);
        if (!slots) return wxString::Format(_L("The logo has %d colours: give a filament for each of them."), int(logo()->colours.size()));
        auto wanted = *slots;
        if (engraved)
            for (int &slot : wanted) slot = std::min(slot, 0); // takes material away, so it has no filament
        auto parts = AssistantLogo::chosen(*logo(), wanted);
        if (parts.empty()) return _L("Nothing is left of the logo. Use at least one of its colours.");
        ExPolygons all;
        for (const auto &part : parts) append(all, part.shape);
        all = union_ex(all);
        const double as_read = AssistantLogo::wide(parts);

        const std::map<std::string, wxString> sides = {{"front", _L("on the front")}, {"back", _L("on the back")}, {"left", _L("on the left side")}, {"right", _L("on the right side")}, {"top", _L("on top")}, {"bottom", _L("on the bottom")}};
        const wxString name      = clean(logo()->name).empty() ? wxString(_L("Logo")) : clean(logo()->name);
        double         wide      = amount.x(), tall = amount.y() > 0 ? amount.y() : engraved ? 0.6 : 1.;
        double         thickness = 0, from = 0, to = 0;
        Transform3d    pose      = Transform3d::Identity();
        if (object) {
            Side side(side_name, object->instance_bounding_box(0));
            for (const auto &[mesh, hollow] : added)
                if (!hollow) side.extend(mesh->transformed_bounding_box(object->instances.front()->get_matrix()));
            const Surface        surface(*object, side, added);
            std::optional<Vec2d> at;
            if (!place.empty()) at = Vec2d(place[0], place[1]);
            // Left to the app, it does not become so small that nobody can recognise it.
            const double smallest = std::max(10., 0.25 * std::min(side.width, side.height * as_read / std::max(1e-3, unscale<double>(get_extents(all).size().y()))));
            const auto   found    = find_text_place(surface, side, AssistantLogo::scaled_to(all, 1 / as_read), wide, at, engraved ? tall + 0.4 : 0., smallest, 500.);
            if (!found) {
                // What does fit, for who wants it that small.
                const auto room = find_text_place(surface, side, AssistantLogo::scaled_to(all, 1 / as_read), 0, at, engraved ? tall + 0.4 : 0., 3., 500.);
                return wxString::Format(_L("%s has no place on that side that is flat enough for this logo. Try a smaller size or another side."), clean(object->name)) +
                       (room ? L" (\x2264 " + number(std::floor(room->letter * 10) / 10) + " mm)" : wxString());
            }
            wide = found->letter;
            // As with a text: raised a bit below the surface, engraved a bit above it.
            from = engraved ? -found->range.to - tall : -found->range.to - 0.2;
            to   = engraved ? -found->range.from + 0.2 : -found->range.from + tall;
            pose = object->instances.front()->get_matrix().inverse() * side.place(found->u, found->v, from);
        } else {
            if (wide == 0) wide = 60;
            if (sign) { // the size is that of the whole plate, of which the border depends on the logo
                const double whole = wide;
                for (int i = 0; i < 8; ++i) wide *= whole / unscale<double>(get_extents(sign_outline(AssistantLogo::scaled_to(all, wide / as_read), logo_border(all, wide / as_read), hole)).size().x());
            }
            thickness = amount.z() > 0 ? amount.z() : 2.;
            if (sign && engraved) tall = std::min(tall, thickness / 2);
            if (!sign && amount.y() == 0) tall = thickness;
            from = !sign ? 0. : engraved ? thickness - tall : thickness - 0.1;
            to   = sign ? from + tall + 0.1 : tall;
        }
        all = AssistantLogo::scaled_to(all, wide / as_read);
        const Vec2d  size  = unscale(get_extents(all).size());
        const double thin  = AssistantLogo::too_thin(all);
        if (thin > 0.95) return _L("The logo is too small to print at this size. Make it larger.");

        std::vector<std::shared_ptr<TriangleMesh>> meshes;
        for (const auto &part : parts) {
            auto mesh = std::make_shared<TriangleMesh>(body(AssistantLogo::scaled_to(part.shape, wide / as_read), to - from));
            if (mesh->empty()) return _L("It is not clear what should be added.");
            if (object) mesh->transform(pose, true);
            else mesh->translate(0.f, 0.f, float(from));
            meshes.push_back(std::move(mesh));
        }
        const Matrix3d turned = pose.linear();
        const bool     rigid  = object && (turned * turned.transpose()).isIdentity(1e-6) && turned.determinant() > 0;
        for (size_t i = 0; i < (object ? parts.size() : 1); ++i) {
            Step &step   = add();
            step.setting = "logo";
            step.slot    = std::max(0, parts[i].slot);
            step.hollow  = engraved;
            step.mesh    = meshes[i];
            step.value   = utf(name) + (parts.size() > 1 ? " " + std::to_string(i + 1) : std::string());
            if (rigid) step.pose = pose;
            if (!object) {
                step.title     = name;
                step.base_slot = plate_slot > 0 ? plate_slot : 1;
                if (sign) step.base = std::make_shared<TriangleMesh>(body(sign_outline(all, logo_border(all, 1), hole), thickness));
                for (size_t k = 1; k < parts.size(); ++k) step.also.emplace_back(meshes[k], std::max(1, parts[k].slot));
            }
            wxString details = wxString::Format(_L("logo of %s mm"), number(size.x()) + L" \x00D7 " + number(size.y()));
            auto     mention = [&details](const wxString &text) { details += ", " + text; };
            if (object) mention(sides.at(side_name));
            if (sign) mention(_L("on a plate of its own"));
            if (hole) mention(_L("with a hole to hang it"));
            mention(wxString::Format(engraved ? _L("%s mm deep") : _L("%s mm raised"), number(tall)));
            if (!engraved)
                for (size_t k = i; k < (object ? i + 1 : parts.size()); ++k)
                    if (parts[k].slot > 0) mention(wxString::Format(_L("Filament %d"), parts[k].slot));
            if (sign && (plate_slot > 0 || parts.front().slot > 0)) mention(_L("plate") + ": " + wxString::Format(_L("Filament %d"), step.base_slot));
            if (thin > 0.1 && i == 0) mention(_L("parts of it are thinner than 0.4 mm and will not be printed"));
            step.detail = details;
        }
        return {};
    }

    // A text or a shape: on a side of an object, or as an object of its own.
    static wxString plan_shape(const Json &action, const ModelObject *object, const std::vector<std::pair<const TriangleMesh *, bool>> &added, Step &step)
    {
        using namespace AssistantShapes;
        const bool               is_text = step.type == "text";
        const std::string        what    = is_text ? action["setting"] : action["value"];
        std::string              kind, side_name;
        bool                     hole = false, engraved = false;
        std::vector<double>      place;
        std::istringstream       words(is_text ? what : action["setting"].get<std::string>() + " " + what);
        for (std::string word; words >> word;) {
            static const std::set<std::string> kinds = {"box", "cylinder", "cone", "sphere", "hexagon", "ring", "loop", "sign"};
            double value   = 0;
            bool   percent = false;
            if (word == "hole") hole = true;
            else if (word == "modifier") step.region = hole = true; // where a hole would come, but it only changes settings
            else if (word == "engraved") engraved = true;
            else if (Side::known(word) && side_name.empty()) side_name = word;
            else if (kinds.count(word) && kind.empty()) kind = word;
            else if (parse_assistant_number(word, value, percent) && !percent) place.push_back(value);
            else return _L("It is not clear what should be added.");
        }
        if ((!place.empty() && place.size() != 2) || (is_text ? !kind.empty() && kind != "sign" : kind.empty() || kind == "sign")) return _L("It is not clear what should be added.");
        if (object ? side_name.empty() || kind == "sign" : !side_name.empty() || !place.empty() || (!is_text && (hole || engraved))) return _L("It is not clear where this should go.");
        for (int i = 0; i < 3; ++i)
            if (step.amount[i] != 0 && (step.amount[i] < 0.2 || step.amount[i] > 500)) return wxString::Format(_L("A size has to be between %s and %s mm."), number(0.2), number(500));

        if ((is_text && object && hole) || (step.region && !object)) return _L("It is not clear what should be added.");
        step.hollow = engraved || (object && hole);
        auto side_of = [&]() {
            Side side(side_name, object->instance_bounding_box(0));
            for (const auto &[mesh, hollow] : added)
                if (!hollow) side.extend(mesh->transformed_bounding_box(object->instances.front()->get_matrix()));
            return side;
        };
        step.slot   = action["parts"].empty() ? 0 : action["parts"][0].get<int>();
        step.base_slot = action["parts"].size() > 1 ? action["parts"][1].get<int>() : engraved && step.slot ? step.slot : 1; // engraved letters are not printed
        const std::map<std::string, wxString> sides = {{"front", _L("on the front")}, {"back", _L("on the back")}, {"left", _L("on the left side")}, {"right", _L("on the right side")}, {"top", _L("on top")}, {"bottom", _L("on the bottom")}};
        wxString   details;
        auto       mention = [&details](const wxString &text) { details += (details.empty() ? "" : ", ") + text; };
        auto       size    = [](double a) { return number(a) + " mm"; };
        std::optional<Vec2d> at;
        if (!place.empty()) at = Vec2d(place[0], place[1]);

        if (is_text) {
            const wxString text = wxString(utf(action["value"].get<std::string>())).Trim().Trim(false);
            if (text.empty() || text.length() > 60 || clean(utf(text)) != text) return _L("This text cannot be used.");
            const ExPolygons outline = text_outline(utf(text), 10); // of 10 mm, scaled down below
            if (outline.empty()) return _L("This text has characters that no font of the app has.");
            auto letters = [&outline](double letter) {
                ExPolygons scaled = outline;
                for (auto &part : scaled) part.scale(letter / 10);
                return scaled;
            };
            step.setting = "text";
            step.value   = utf(text);
            mention(wxString::Format(_L("text \"%s\""), text));
            double       tall = step.amount.y() > 0 ? step.amount.y() : step.hollow ? 0.6 : 1.;
            double       letter = step.amount.x();
            if (!object) {
                if (letter == 0) letter = 10;
                const double thickness = step.amount.z() > 0 ? step.amount.z() : 2.;
                const auto   shape     = letters(letter);
                step.title = text;
                step.base  = std::make_shared<TriangleMesh>(make_sign(shape, letter, thickness, hole));
                if (step.hollow) tall = std::min(tall, thickness / 2);
                // Raised letters start a bit in the plate, so that they are one piece, and engraved ones a bit above it.
                step.mesh  = std::make_shared<TriangleMesh>(body(shape, tall + 0.1));
                step.mesh->translate(0.f, 0.f, float(step.hollow ? thickness - tall : thickness - 0.1));
                mention(_L("on a plate of its own"));
                if (hole) mention(_L("with a hole to hang it"));
            } else {
                const Side    side = side_of();
                const Surface surface(*object, side, added);
                const auto    found = find_text_place(surface, side, letters(1), letter, at, step.hollow ? tall + 0.4 : 0.);
                if (!found) return wxString::Format(_L("%s has no place on that side that is flat enough for this text. Try a smaller size, a shorter text or another side."), clean(object->name));
                letter = found->letter;
                // Raised letters start a bit below the surface and engraved ones a bit above it.
                const double from = step.hollow ? -found->range.to - tall : -found->range.to - 0.2, to = step.hollow ? -found->range.from + 0.2 : -found->range.from + tall;
                step.mesh = std::make_shared<TriangleMesh>(body(letters(letter), to - from));
                const Transform3d pose = object->instances.front()->get_matrix().inverse() * side.place(found->u, found->v, from);
                step.mesh->transform(pose, true);
                if (const Matrix3d turned = pose.linear(); (turned * turned.transpose()).isIdentity(1e-6) && turned.determinant() > 0) step.pose = pose;
                mention(sides.at(side_name));
            }
            mention(wxString::Format(_L("letters of %s mm"), number(letter)));
            mention(wxString::Format(step.hollow ? _L("%s mm deep") : _L("%s mm raised"), number(tall)));
        } else {
            const std::map<std::string, wxString> names = {{"box", _L("block")}, {"cylinder", _L("cylinder")}, {"cone", _L("cone")}, {"sphere", _L("ball")}, {"hexagon", _L("hexagon")}, {"ring", _L("ring")}, {"loop", _L("eyelet")}};
            const bool ring    = kind == "ring" || kind == "loop";
            const bool through = step.hollow && step.amount.z() == 0 && kind != "sphere" && kind != "cone";
            Vec3d      own     = step.amount;
            if (own.x() == 0) own.x() = step.hollow ? 5 : kind == "loop" ? 10 : object ? 10 : 20;
            if (own.y() == 0) own.y() = ring ? own.x() / 2 : own.x();
            if (own.z() == 0 && kind == "loop" && object) own.z() = std::clamp(Side(side_name, object->instance_bounding_box(0)).height, 0.4, 3.); // as thin as a tag
            if (own.z() == 0) own.z() = kind == "loop" ? 3 : ring ? own.x() / 5 : own.x();
            if (kind == "cylinder" || kind == "hexagon" || kind == "cone" || kind == "sphere") own.y() = own.x();
            if (kind == "sphere") own.z() = own.x();
            if (ring && own.y() > own.x() - 0.8) return _L("The hole in the ring is too large.");
            if (kind == "loop" && (!object || step.hollow)) return _L("It is not clear where this should go.");
            step.setting = kind;
            const wxString what = step.region ? _L("Modifier") : _L("hole");
            step.value   = utf(step.hollow ? what : names.at(kind));
            mention(step.hollow ? what + " (" + names.at(kind) + ")" : names.at(kind));
            if (!object) {
                step.title = names.at(kind);
                step.mesh  = std::make_shared<TriangleMesh>(make_shape(kind, own));
                details.clear();
                mention(_L("new object"));
            } else {
                const Side          side = side_of();
                const Surface       surface(*object, side, added);
                const wxString      no_place = wxString::Format(_L("%s has no material at that place."), clean(object->name));
                Transform3d         pose;
                if (kind == "loop") {
                    // It lies flat, or stands upright on top. Its hole just touches the object, so the ring runs into it.
                    const bool upright = side_name == "top" || side_name == "bottom";
                    const double v     = at ? at->y() : upright ? 0. : own.z() / 2 - side.height / 2, u = at ? at->x() : 0.;
                    const auto depth   = surface.depth(u, at || upright ? v : std::min(own.z(), side.height) / 2 - side.height / 2);
                    if (!depth) return no_place;
                    pose = side.place(u, v, own.y() / 2 - *depth) * Eigen::AngleAxisd(PI / 2, Vec3d::UnitX()) * Eigen::Translation3d(0, 0, -own.z() / 2);
                } else {
                    const double u = at ? at->x() : 0., v = at ? at->y() : 0.;
                    const auto   depth = surface.depth(u, v);
                    if (!depth) return no_place;
                    if (step.hollow && !step.region && own.x() > 0.95 * side.width && own.y() > 0.95 * side.height) return wxString::Format(_L("Nothing of %s would remain around this hole."), clean(object->name));
                    // Half of it sticks out, or as much of it as was asked. It has to touch what it stands on.
                    if (kind == "sphere") pose = side.place(u, v, -*depth + (step.amount.z() <= 0 ? 0. : step.hollow ? own.x() / 2 - step.amount.z() : std::min(step.amount.z(), own.x() - 0.2) - own.x() / 2));
                    else if (step.hollow) {
                        // From just above the highest surface around it down to the depth, counted from the middle.
                        const double length = through ? side.through + 2 : own.z() + *depth + 1;
                        if (kind == "cone") pose = side.place(u, v, -*depth + 0.01) * Eigen::AngleAxisd(PI, Vec3d::UnitX());
                        else {
                            own.z() = length;
                            pose    = side.place(u, v, 1 - length);
                        }
                    } else {
                        const double w = own.x(), h = kind == "box" ? own.y() : own.x();
                        // Its corners can lie outside a round shape, so look at the square within.
                        const double part  = kind == "box" ? 0.98 : 0.69;
                        const auto   range = surface.range(u, v, w * part, h * part, 0, 3);
                        if (!range) return wxString::Format(_L("%s is not flat enough there, or too small, for this shape."), clean(object->name));
                        pose    = side.place(u, v, -range->to - 0.2);
                        own.z() += range->to - range->from + 0.2;
                    }
                }
                step.mesh = std::make_shared<TriangleMesh>(make_shape(kind, own));
                step.mesh->transform(object->instances.front()->get_matrix().inverse() * pose, true);
                mention(sides.at(side_name));
            }
            const Vec3d shown(own.x(), own.y(), step.amount.z() > 0 ? step.amount.z() : own.z());
            if (kind == "sphere") mention(size(shown.x()));
            else if (kind == "box") mention(number(shown.x()) + L" \x00D7 " + number(shown.y()) + (through ? wxString(" mm") : L" \x00D7 " + size(shown.z())));
            else mention(L"\x00D8 " + (ring ? number(shown.x()) + "/" + number(shown.y()) : number(shown.x())) + (through ? wxString(" mm") : L" \x00D7 " + size(shown.z())));
            if (through) mention(_L("all the way through"));
        }
        if (step.mesh->empty()) return _L("It is not clear what should be added.");
        if (step.slot && !step.hollow) mention(wxString::Format(_L("Filament %d"), step.slot));
        if (step.base && step.slot && (step.hollow || step.base_slot != step.slot)) mention(_L("plate") + ": " + wxString::Format(_L("Filament %d"), step.base_slot));
        step.detail = details;
        return {};
    }

    // Turns proposed actions into steps, built from the live project and never from the text of a
    // provider. Returns why the proposal is refused.
    // Whether every object that stays also keeps something solid.
    static bool keeps_solid(Plater *p, const std::vector<Step> &steps)
    {
        const auto                          &objects = p->model().objects;
        std::map<int, std::map<int, bool>>   solid; // object -> its parts
        std::set<int>                        gone;
        for (const auto &step : steps) {
            if (step.object < 0 || (step.type != "remove" && step.type != "kind" && step.type != "detach")) continue;
            if (step.part < 0 && step.type != "detach") { gone.insert(step.object); continue; }
            auto &parts = solid[step.object];
            if (parts.empty())
                for (size_t i = 0; i < objects[step.object]->volumes.size(); ++i) parts[int(i)] = objects[step.object]->volumes[i]->is_model_part();
            for (int part : step.parts) parts[part] = false;
            if (step.part >= 0) parts[step.part] = step.type == "kind" && step.value == "solid";
        }
        return std::all_of(solid.begin(), solid.end(), [&gone](const auto &object) {
            return gone.count(object.first) || std::any_of(object.second.begin(), object.second.end(), [](const auto &part) { return part.second; });
        });
    }

    // captured: the objects as they are now, if they are known already.
    static wxString plan(Plater *p, const Json &actions, std::vector<Step> &steps, const Checks &checks, const Json *captured = nullptr)
    {
        const auto                  &objects   = p->model().objects;
        const Json                   looked    = captured ? Json() : capture_objects(p), filaments = capture_filaments(p);
        const Json                  &state     = captured ? *captured : looked;
        std::map<int, std::set<int>> removed; // object -> parts, no parts: the whole object
        std::map<int, Step>          variants;
        size_t                       triangles = 0; // of all drawings together
        const auto plate      = p->get_partplate_list().get_curr_plate();
        int        last_plate = p->get_partplate_list().get_plate_count(); // including the new ones of this proposal
        int        new_plate  = last_plate + 1; // the one that "a new plate" means
        const bool comparing  = std::any_of(actions.begin(), actions.end(), [](const Json &action) { return action["variant"] != 0; });
        const bool new_process = std::any_of(actions.begin(), actions.end(), [](const Json &action) { return action["type"] == "profile" && action["setting"] == "process"; });
        const bool new_layers  = new_process || std::any_of(actions.begin(), actions.end(), [](const Json &action) {
            return (action["type"] == "range" && (action["setting"] == "layer_height" || action["setting"] == "")) || (action["type"] == "set" && (action["setting"] == "layer_height" || action["setting"] == "initial_layer_print_height" || action["setting"] == "raft_layers")); });
        const bool new_place   = std::any_of(actions.begin(), actions.end(), [](const Json &action) { return action["type"] == "plate" || (action["type"] == "copy" && action["value"] == "plates"); });
        auto       changes     = layer_changes(p).gcodes; // as they are after the steps so far
        std::set<std::pair<int, int>> taken; // parts that stop being a part of their own
        std::map<const ModelVolume *, size_t> triangles_of; // after the steps so far
        size_t                       smoothed = 0, copied = 0; // in the whole order
        auto object_name = [&](int index) { return clean(objects[index]->name); };
        auto new_name    = [](const Json &action) { // empty if it cannot be used
            const std::string value = action["value"];
            const wxString    text  = wxString(utf(value)).Trim().Trim(false);
            return text.length() > 60 || clean(utf(text)) != text || Plater::has_illegal_filename_characters(text) ? wxString() : text;
        };

        auto about = [](const Json &action, int index) { return std::count(action["objects"].begin(), action["objects"].end(), index) > 0; };
        // Whether this proposal changes what the object, or a part of it, would follow without a value of its own.
        auto changes_above = [&](const Json &action, int index, bool part) {
            return new_process || std::any_of(actions.begin(), actions.end(), [&](const Json &other) {
                return other["type"] == "set" && other["setting"] == action["setting"] && (other["objects"].empty() || (part && other["parts"].empty() && about(other, index)));
            });
        };
        // Objects that become one object in this proposal may be above the plate until then.
        auto joined = [&](int index) { return std::any_of(actions.begin(), actions.end(), [&](const Json &other) { return other["type"] == "merge" && about(other, index); }); };
        // Changes the shape of an object by what happens to its parts.
        auto reshapes = [](const Json &other) {
            static const std::set<std::string> always = {"kind", "units", "smooth"}, with_parts = {"move", "align", "rotate", "scale", "mirror", "distribute", "copy", "split", "merge", "retext"};
            return always.count(other["type"]) > 0 || (!other["parts"].empty() && with_parts.count(other["type"]) > 0);
        };

        for (const auto &action : actions) {
            const std::string type   = action["type"];
            const auto        chosen = action["objects"].get<std::vector<int>>();
            auto              parts  = action["parts"].get<std::vector<int>>();
            const Vec3d       amount(action["x"], action["y"], action["z"]);
            for (int index : chosen)
                if (size_t(index) >= objects.size()) return _L("An object does not exist.");
            // What changes the shape of an object, also for one of its parts.
            static const std::set<std::string> moving = {"move", "rotate", "scale", "mirror", "align", "distribute", "copy", "split", "merge", "repair", "simplify", "smooth", "units", "retext"};
            static const std::set<std::string> for_parts = {"remove", "filament", "rename", "kind", "set"};
            const bool moves_parts = moving.count(type) > 0;
            // All there is of an object is the object itself.
            if ((moves_parts || type == "set") && type != "align" && type != "retext" && chosen.size() == 1 && objects[chosen[0]]->volumes.size() == 1 && parts == std::vector<int>{0} &&
                // Next to a part that this proposal adds, "only the base" is something else than the whole object.
                (type != "set" || !per_part(action["setting"]) || std::none_of(actions.begin(), actions.end(), [&](const Json &other) { return adds_part(other["type"]) && about(other, chosen[0]); })))
                parts.clear();
            const bool on_parts = !parts.empty() && (moves_parts || for_parts.count(type) > 0); // for support they are overhangs
            if (on_parts) {
                if (chosen.size() != 1) return _L("Parts have to belong to one object.");
                // The parts that this proposal adds follow after those that are there.
                size_t added = 0;
                if (type == "set")
                    for (const auto &other : actions)
                        if (adds_part(other["type"]) && about(other, chosen[0])) added += parts_added(other);
                for (int part : parts)
                    if (size_t(part) >= objects[chosen[0]]->volumes.size() + added) return _L("A part does not exist.");
            }
            if (on_parts && (moves_parts || type == "kind") && objects[chosen[0]]->is_cut()) return _L("Objects with cut connectors are not supported.");
            // The other actions work on whole objects, which is not what an order about one part means.
            if (!parts.empty() && !on_parts && type != "support" && !adds_part(type))
                for (int index : chosen)
                    for (size_t i = 0; i < objects[index]->volumes.size(); ++i)
                        if (objects[index]->volumes[i]->is_model_part() && std::find(parts.begin(), parts.end(), int(i)) == parts.end())
                            return wxString::Format(_L("%s can only be changed as a whole, not one part of it."), object_name(index));
            if (comparing && (type != "set" || !chosen.empty() || action["variant"] == 0)) return _L("Only print settings for the whole project can be compared, and not together with other changes.");
            static const std::set<std::string> without_object = {"set", "orient", "arrange", "slice", "profile", "pause", "swap", "plate", "bed", "text", "logo", "shape", "design", "save", "export", "info"};
            if (chosen.empty() && !without_object.count(type)) return _L("It is not clear which object this is about.");
            if (type != "set" && type != "slice" && type != "profile" && type != "plate" && type != "bed" && !adds_part(type) && type != "design" && type != "save" && type != "info" && objects.empty()) return _L("There is no object on the plate.");

            auto add = [&](int object, int part) -> Step & {
                Step step;
                step.type   = type;
                step.object = object;
                step.part   = part;
                step.amount = amount;
                if (object >= 0) step.title = part >= 0 ? clean(objects[object]->volumes[part]->name) : object_name(object);
                steps.push_back(step);
                return steps.back();
            };

            if (type == "remove") {
                for (int index : chosen) {
                    const auto object = objects[index];
                    if (object->is_cut()) return _L("Objects with cut connectors are not supported.");
                    if (parts.empty()) {
                        if (!removed.count(index) || !removed[index].empty()) add(index, -1).detail = _L("whole object") + (object->volumes.size() > 1 ? ", " + parts_text(int(object->volumes.size())) : wxString());
                        removed[index].clear();
                        continue;
                    }
                    if (object->instances.size() != 1) return _L("Parts of an object with several copies are not supported.");
                    if (removed.count(index) && removed[index].empty()) continue;
                    for (int part : parts) {
                        if (!removed[index].insert(part).second) continue;
                        const auto &row  = state[index]["parts"][part];
                        const auto &size = row["size_mm"];
                        Step       &step = add(index, part);
                        step.detail = comma(wxString::Format(L"%.1f \x00D7 %.1f \x00D7 %.1f mm", size[0].get<double>(), size[1].get<double>(), size[2].get<double>()));
                        for (const auto &filament : filaments)
                            if (std::find(row["slots"].begin(), row["slots"].end(), filament["slot"]) != row["slots"].end()) step.filaments.push_back(filament);
                    }
                }
            } else if (type == "set") {
                const std::string             key = action["setting"];
                std::unique_ptr<ConfigOption> option;
                if (const auto keys = filament_keys(p); std::find(keys.begin(), keys.end(), key) != keys.end()) {
                    if (!chosen.empty()) return wxString::Format(_L("%s belongs to a filament and not to an object."), setting_name(key));
                    if (comparing) return _L("Only print settings for the whole project can be compared, and not together with other changes.");
                    const int  slot    = amount.x() == 0 && filaments.size() == 1 ? 1 : int(amount.x());
                    const auto profile = slot == amount.x() || amount.x() == 0 ? filament_profile(slot) : nullptr;
                    if (!profile) return _L("That filament is not in the project.");
                    if (std::any_of(actions.begin(), actions.end(), [](const Json &other) { return (other["type"] == "profile" && other["setting"] == "filament") || other["type"] == "bed"; }))
                        return _L("Change the filament profile or the plate first, and ask for the settings of the filament after that.");
                    // Bambu Studio keeps unsaved changes of one filament profile at a time.
                    const auto &edited = wxGetApp().preset_bundle->filaments;
                    if (edited.current_is_dirty() && edited.get_edited_preset().name != profile->name)
                        return wxString::Format(_L("The filament profile %s has changes that were not saved. Save or discard those first."), clean(edited.get_edited_preset().name));
                    if (std::any_of(steps.begin(), steps.end(), [&](const Step &other) { return other.type == "set" && other.slot && filament_profile(other.slot)->name != profile->name; }))
                        return _L("The settings of one filament profile can be changed at a time.");
                    const wxString refusal = read_setting(key, action["value"], option, profile);
                    if (!refusal.empty()) return refusal;
                    const std::string before = profile->config.opt_serialize(key);
                    if (before == option->serialize()) continue; // already so
                    if (std::any_of(steps.begin(), steps.end(), [&](const Step &other) { return other.slot && other.type == "set" && other.setting == key; })) return _L("The proposal contains a step twice.");
                    wxString also;
                    for (size_t i = 0; i < filaments.size(); ++i)
                        if (int(i) + 1 != slot && filaments[i]["name"] == profile->name) also += (also.empty() ? "" : ", ") + wxString::Format("%d", int(i) + 1);
                    Step &step   = add(-1, -1);
                    step.slot    = slot;
                    step.setting = key;
                    step.value   = option->serialize();
                    step.title   = setting_name(key) + " (" + wxString::Format(_L("Filament %d"), slot) + ")";
                    step.detail  = shown_value(key, before) + L" \x2192 " + shown_value(key, step.value);
                    if (!also.empty()) step.detail += " (" + wxString::Format(_L("also for filament %s, with the same profile"), also) + ")";
                    step.filaments = Json::array({filaments[slot - 1]});
                    continue;
                }
                const bool                    drop    = action["value"] == "project" && !chosen.empty();
                if (drop) { // the project can have a value per nozzle, which the assistant cannot give itself
                    if (!print_config().has(key) || std::find(setting_keys().begin(), setting_keys().end(), key) == setting_keys().end()) return wxString::Format(_L("The assistant cannot change the setting %s."), clean(key));
                    option.reset(print_config().option(key)->clone());
                } else if (const wxString refusal = read_setting(key, action["value"], option); !refusal.empty())
                    return refusal;
                if (!chosen.empty() && !per_object(key)) return wxString::Format(_L("%s always applies to the whole project."), setting_name(key));
                if (!parts.empty() && !per_part(key)) return wxString::Format(_L("%s cannot be different for one part of an object."), setting_name(key));
                for (int part : parts) {
                    const auto  object = objects[chosen[0]];
                    const int   fresh  = part - int(object->volumes.size());
                    const auto  volume = fresh < 0 ? object->volumes[part] : nullptr;
                    if (volume && !volume->is_model_part() && !volume->is_modifier() &&
                        std::none_of(actions.begin(), actions.end(), [&](const Json &other) { return other["type"] == "kind" && about(other, chosen[0]) && std::count(other["parts"].begin(), other["parts"].end(), part) && (other["value"] == "solid" || other["value"] == "modifier"); }))
                        return wxString::Format(_L("%s has no print settings of its own, because it is not printed."), clean(volume->name));
                    const bool        own   = volume && volume->config.has(key);
                    const std::string above = object->config.has(key) ? object->config.opt_serialize(key) : print_config().opt_serialize(key);
                    const std::string before = own ? volume->config.opt_serialize(key) : above, after = drop ? above : option->serialize();
                    if (drop ? !own : before == after && (own || !changes_above(action, chosen[0], true))) continue; // already so
                    Step &step   = add(chosen[0], fresh < 0 ? part : -1);
                    step.fresh   = std::max(-1, fresh);
                    step.setting = key;
                    step.drop    = drop;
                    step.value   = drop ? std::string() : after;
                    step.title   = setting_name(key) + " (" + (volume ? clean(volume->name) : wxString(_L("new part"))) + ")";
                    step.detail  = (before == after && !drop ? wxString() : shown_value(key, before) + L" \x2192 ") + shown_value(key, after) + (drop ? ", " + _L("no value of its own anymore") : wxString());
                }
                if (!parts.empty()) continue;
                if (chosen.empty() && plate_has_own(plate, key)) return wxString::Format(_L("This plate has its own setting for %s. Change it in the settings of the plate."), setting_name(key));
                std::vector<int> targets = chosen;
                if (targets.empty()) targets.push_back(-1);
                for (int index : targets) {
                    const bool        own    = index >= 0 && objects[index]->config.has(key);
                    const std::string before = own ? objects[index]->config.opt_serialize(key) : print_config().opt_serialize(key);
                    if (drop && !own) continue;
                    if (!drop && before == option->serialize() && !(index < 0 ? new_process : !own && changes_above(action, index, false))) continue; // already so
                    if (!drop && index >= 0 && key == "layer_height" && !objects[index]->layer_height_profile.empty()) return wxString::Format(_L("%s has a variable layer height. Remove that first."), object_name(index));
                    if (comparing) {
                        Step &variant = variants[action["variant"].get<int>()];
                        Step  step;
                        step.type    = type;
                        step.setting = key;
                        step.value   = option->serialize();
                        variant.detail += (variant.detail.empty() ? "" : ", ") + setting_name(key) + " " + shown_value(key, step.value) + keep_their_own(p, actions, key, step.value);
                        variant.variant.push_back(step);
                        continue;
                    }
                    Step &step  = add(index, -1);
                    step.setting = key;
                    step.value   = option->serialize();
                    step.drop    = drop;
                    step.title   = setting_name(key) + (index >= 0 ? " (" + object_name(index) + ")" : wxString());
                    // With another profile the old value says nothing.
                    step.detail  = (new_process && index < 0) || (before == step.value && !drop) ? shown_value(key, step.value) : shown_value(key, before) + L" \x2192 " + shown_value(key, step.value);
                    if (drop) step.detail += ", " + _L("no value of its own anymore");
                    if (index < 0) step.detail += keep_their_own(p, actions, key, step.value);
                }
            } else if (type == "filament") {
                const int slot = int(amount.x());
                if (slot != amount.x() || slot < 1 || size_t(slot) > filaments.size()) return _L("That filament is not in the project.");
                const size_t earlier = steps.size();
                bool         only_painted = false;
                for (int index : chosen) {
                    std::vector<int> targets = parts;
                    // An object with one part keeps its filament on the object.
                    if (targets.empty() || objects[index]->volumes.size() == 1) targets = {-1};
                    for (int part : targets) {
                        if (part >= 0 && !objects[index]->volumes[part]->is_model_part() && !objects[index]->volumes[part]->is_modifier()) return _L("This part has no filament.");
                        std::set<int> before;
                        for (const auto &row : state[index]["parts"])
                            if (part < 0 ? row["solid"].get<bool>() : row["index"] == part) before.insert(std::max(1, row["slot"].get<int>()));
                        const auto of_part = part < 0 ? nullptr : objects[index]->volumes[part];
                        const bool painted = std::any_of(objects[index]->volumes.begin(), objects[index]->volumes.end(), [&](const ModelVolume *one) { return (!of_part || one == of_part) && !one->mmu_segmentation_facets.empty(); });
                        const bool kept    = before == std::set<int>{slot};
                        only_painted |= kept && painted;
                        // Another filament for the whole object would change this part as well.
                        if (kept && (part < 0 || std::none_of(actions.begin(), actions.end(), [&](const Json &other) { return other["type"] == "filament" && other["parts"].empty() && about(other, index); }))) continue; // already so
                        Step &step = add(index, part);
                        step.slot      = slot;
                        step.detail    = kept ? wxString::Format(_L("Filament %d"), slot) : before.size() == 1 ? wxString::Format(L"filament %d \x2192 %d", *before.begin(), slot) : wxString::Format(_L("everything to filament %d"), slot);
                        if (painted && !kept) step.detail += " (" + _L("painted colours stay") + ")";
                        step.filaments = Json::array({filaments[slot - 1]});
                    }
                }
                if (only_painted && steps.size() == earlier && actions.size() == 1) return _L("Only painted colours differ from this filament. The assistant cannot change those.");
            } else if (type == "range") {
                const std::string key  = action["setting"], value = action["value"];
                const bool        gone = key.empty() && value == "remove";
                std::unique_ptr<ConfigOption> option;
                if (!gone) {
                    const wxString refusal = read_setting(key, value, option);
                    if (!refusal.empty()) return refusal;
                    if (!per_range(key)) return wxString::Format(_L("%s cannot be different between two heights."), setting_name(key));
                }
                for (int index : chosen) {
                    const auto   object = objects[index];
                    if (object->instances.empty()) return _L("An object does not exist.");
                    const double size = object->instance_bounding_box(0).size().z();
                    const double from = std::max(0., amount.y()), to = amount.z() <= 0 ? size : std::min(amount.z(), size);
                    if (to - from < 0.2) return wxString::Format(_L("%s is %s mm high. The assistant needs a start and an end within that."), object_name(index), number_text(size));
                    // A range also keeps the layer height that the object has at this moment.
                    if (key != "layer_height" && (new_process || std::any_of(actions.begin(), actions.end(), [](const Json &other) { return other["type"] == "set" && other["setting"] == "layer_height"; })))
                        return _L("Change the layer height or the profile first, and ask for a height range after that.");
                    // The heights are those of the object as it is now.
                    for (const auto &other : actions) {
                        static const std::set<std::string> moves = {"rotate", "scale", "mirror", "orient", "remove", "cut", "split", "merge"};
                        const auto about = other["objects"].get<std::vector<int>>();
                        if ((moves.count(other["type"]) || reshapes(other)) && (std::find(about.begin(), about.end(), index) != about.end() || (about.empty() && other["type"] == "orient")))
                            return _L("Change the object first, and ask for a height range after that.");
                    }
                    if (gone && std::none_of(object->layer_config_ranges.begin(), object->layer_config_ranges.end(), [&](const auto &own) { return own.first.first < to - 0.05 && own.first.second > from + 0.05; }))
                        return wxString::Format(_L("%s has no height range there."), object_name(index));
                    if (key == "layer_height") {
                        // Bambu Studio only follows one of the two.
                        if (!object->layer_height_profile.empty()) return wxString::Format(_L("%s has a variable layer height. Remove that first."), object_name(index));
                    }
                    Step &step   = add(index, -1);
                    step.reason  = gone ? "" : "set"; // the same words order it
                    step.careful = gone;
                    step.setting = key;
                    step.value   = gone ? std::string() : option->serialize();
                    step.amount  = Vec3d(0, from, to);
                    const wxString heights = number_text(from) + L" \x2013 " + number_text(to);
                    step.detail  = gone ? wxString::Format(_L("no own settings at a height of %s mm"), heights) :
                                          wxString::Format(_L("%s at a height of %s mm"), setting_name(key) + " " + shown_value(key, step.value), heights);
                }
            } else if (type == "rename") {
                if (chosen.size() != 1 || parts.size() > 1) return _L("Only one object or part can get this name.");
                const wxString text = new_name(action);
                if (text.empty()) return _L("This name cannot be used.");
                // "Merge them and call it Rose" names the result.
                if (parts.empty() && std::any_of(actions.begin(), actions.end(), [&](const Json &other) { return other["type"] == "merge" && other["value"] == "" && other["parts"].empty() && std::count(other["objects"].begin(), other["objects"].end(), chosen[0]); })) continue;
                const int  index = chosen[0], part = parts.empty() || objects[index]->volumes.size() == 1 ? -1 : parts[0]; // a single part goes by the name of its object
                if (utf(text) == (part < 0 ? objects[index]->name : objects[index]->volumes[part]->name)) continue; // already so
                Step &step  = add(index, part);
                step.value  = utf(text);
                step.detail = wxString::Format(_L("new name: %s"), text);
            } else if (adds_part(type)) {
                if (chosen.size() > 1) return _L("Text and shapes are added to one object at a time.");
                if ((type != "logo" && parts.size() > (type == "text" && chosen.empty() ? 2 : 1)) || std::any_of(parts.begin(), parts.end(), [&](int slot) { return slot < (type == "logo" ? 0 : 1) || size_t(slot) > filaments.size(); })) return _L("That filament is not in the project.");
                const int index = chosen.empty() ? -1 : chosen[0];
                for (const auto &other : actions) {
                    static const std::set<std::string> fits = {"set", "filament", "move", "rename", "text", "logo", "shape", "copy", "plate"};
                    const auto about = other["objects"].get<std::vector<int>>();
                    if (index >= 0 && std::find(about.begin(), about.end(), index) != about.end() && (!fits.count(other["type"]) || reshapes(other))) return _L("Add this in a separate order: another step in this proposal is about the same object.");
                }
                if (index >= 0 && objects[index]->is_cut()) return _L("Objects with cut connectors are not supported.");
                std::vector<std::pair<const TriangleMesh *, bool>> added; // by the steps before this one
                for (const auto &step : steps)
                    if (index >= 0 && step.object == index && step.mesh && !step.region) added.emplace_back(step.mesh.get(), step.hollow);
                const auto     object  = index < 0 ? nullptr : objects[index];
                const wxString refused = type == "logo" ? plan_logo(action, object, added, [&]() -> Step & { return add(index, -1); }) : plan_shape(action, object, added, add(index, -1));
                if (!refused.empty()) return refused;
                if (index < 0 && type != "text") { // cylinder, cylinder 2, ...
                    const wxString first = steps.back().title;
                    auto known = [&](const wxString &name) {
                        return std::any_of(objects.begin(), objects.end(), [&name](const ModelObject *object) { return object->name == utf(name); }) ||
                               std::any_of(steps.begin(), std::prev(steps.end()), [&name](const Step &step) { return step.mesh && step.object < 0 && step.title == name; });
                    };
                    for (int i = 2; known(steps.back().title); ++i) steps.back().title = first + wxString::Format(" %d", i);
                }
            } else if (type == "design") {
                if (chosen.size() > 1) return _L("It is not clear which object this is about.");
                const int index   = chosen.empty() ? -1 : chosen[0];
                if (index >= 0) {
                    if (!drawing_of(*objects[index])) return _L("Only what the assistant drew in this session, without later changes to its shape, can be drawn again. Ask for a new drawing instead.");
                    if (objects[index]->is_cut()) return _L("Objects with cut connectors are not supported.");
                    for (const auto &other : actions) {
                        const auto about = other["objects"].get<std::vector<int>>();
                        if (&other != &action && std::find(about.begin(), about.end(), index) != about.end()) return _L("Add this in a separate order: another step in this proposal is about the same object.");
                    }
                }
                const Json &pieces = action["pieces"];
                for (const auto &piece : pieces)
                    if (piece["hole"] == false && piece["slot"] > int(filaments.size())) return _L("That filament is not in the project.");
                const auto drawing = made(pieces);
                for (const auto &part : drawing->parts) triangles += part.mesh.facets_count() * (index < 0 ? std::clamp(int(std::lround(amount.x())), 1, 20) : 1);
                if (drawing->heavy || triangles > 3000000) return _L("The drawing has too much detail. Ask for a simpler one.");
                if (drawing->failed) BOOST_LOG_TRIVIAL(warning) << "Assistant: piece " << drawing->failed << " cannot be made: " << AssistantDrawing::compact(pieces).dump();
                if (drawing->failed) return wxString::Format(_L("Piece %d of the drawing cannot be made. Ask for it again, or describe it differently."), drawing->failed);
                if (drawing->parts.empty()) return _L("Nothing is left of the drawing. Ask for it again, or describe it differently.");
                const Vec3d         size = drawing->box.size(), taken = index < 0 || objects[index]->instances.empty() ? size : drawing->box.transformed(objects[index]->instances.front()->get_transformation().get_matrix_no_offset()).size();
                const wxString      sizes = number(size.x()) + L" \x00D7 " + number(size.y()) + L" \x00D7 " + number(size.z()) + " mm";
                const BoundingBoxf3 room = plate->get_build_volume();
                if (taken.x() > room.size().x() || taken.y() > room.size().y() || taken.z() > room.size().z()) return wxString::Format(_L("The drawing is too large for the plate: %s."), sizes);
                const wxString name = new_name(action);
                bool           gone = false; // something of the object that cannot come along
                if (index >= 0) {
                    const auto names = part_names(drawing->parts, name.empty() ? objects[index]->name : utf(name));
                    std::vector<size_t> found;
                    const Drawing      *old       = drawn(*objects[index], found);
                    const auto          names_now = names_in(*objects[index], *old, found);
                    gone = !objects[index]->brim_points.empty();
                    for (size_t i = 0; i < names_now.size(); ++i) {
                        const ModelVolume *v     = objects[index]->volumes[i];
                        const bool         stays = names.size() == 1 && names_now.size() == 1 || std::count(names.begin(), names.end(), names_now[i]);
                        gone |= v->is_mm_painted() || v->is_seam_painted() || v->is_fdm_support_painted() || v->is_fuzzy_skin_facets_painted() || (!stays && !own_settings(*v).empty());
                    }
                }
                Step &step   = add(index, -1);
                step.drawing = drawing;
                step.pieces  = AssistantDrawing::compact(pieces);
                step.careful = gone || (index >= 0 && !objects[index]->layer_height_profile.empty() && !same_height(*objects[index], *drawing));
                step.times   = index < 0 ? std::clamp(int(std::lround(amount.x())), 1, 20) : 1;
                step.value   = utf(name);
                if (!name.empty() || index < 0) step.title = name.empty() ? _L("Drawing") : name;
                step.detail  = (index < 0 ? _L("new object") : _L("drawn again")) + ", " + sizes;
                if (step.times > 1) step.detail = wxString::Format(L"%d\x00D7 ", step.times) + step.detail;
                std::vector<int> slots;
                for (const auto &part : drawing->parts)
                    if (!std::count(slots.begin(), slots.end(), part.slot())) slots.push_back(part.slot());
                if (drawing->parts.size() > slots.size()) step.detail += ", " + parts_text(int(drawing->parts.size()));
                if (slots.size() > 1 || slots[0] != 1)
                    for (const int slot : slots) step.detail += ", " + wxString::Format(_L("Filament %d"), slot);
                if (drawing->loose > 1) step.detail += ", " + wxString::Format(_L("%d loose pieces"), drawing->loose);
                if (step.careful) step.detail += " (" + _L("painting, brim ears, a variable layer height and settings of separate parts are lost") + ")";
            } else if ((type == "split" || type == "merge" || type == "copy") && !parts.empty()) {
                const auto  object  = objects[chosen[0]];
                const auto &volumes = object->volumes;
                auto together = [&](Step &step) { // a step that is about all these parts
                    step.part   = -1;
                    step.parts  = parts;
                    step.reason = type;
                    for (int part : parts) step.ids.push_back(volumes[part]->id().id);
                    step.title  = clean(volumes[parts[0]]->name) + (parts.size() > 1 ? wxString::Format(" +%d", int(parts.size()) - 1) : wxString());
                };
                if (type == "copy") {
                    const int copies = int(amount.x());
                    if (copies != amount.x() || copies < 1 || (copied += copies * parts.size()) > 50) return _L("1 to 50 copies can be added at once.");
                    if (action["value"] != "") return _L("Only a whole object can be copied to other plates.");
                    for (int part : parts) {
                        Step &step  = add(chosen[0], part);
                        step.type   = "copypart";
                        step.reason = type;
                        step.times  = copies;
                        step.amount = Vec3d(amount.y(), amount.z(), 0);
                        step.detail = wxString::Format(copies == 1 ? _L("%d extra copy") : _L("%d extra copies"), copies) + ", " + _L("in the same object");
                        for (int axis = 0; axis < 2; ++axis)
                            if (step.amount[axis] != 0) step.detail += ", " + wxString("XY"[axis]) + " " + (step.amount[axis] > 0 ? "+" : "") + number(step.amount[axis]) + " mm";
                    }
                } else if (type == "merge") {
                    if (action["setting"] != "") return _L("It is not clear how to merge.");
                    if (parts.size() < 2) return _L("At least two parts are needed to merge them.");
                    if (std::any_of(parts.begin(), parts.end(), [&](int part) { return volumes[part]->type() != volumes[parts[0]]->type(); }) &&
                        std::none_of(actions.begin(), actions.end(), [&](const Json &other) { return other["type"] == "kind" && about(other, chosen[0]); }))
                        return _L("Only parts of the same kind can become one part.");
                    Step &step = add(chosen[0], parts[0]);
                    step.type  = "fuse";
                    together(step);
                    const wxString text = action["value"] == "" ? wxString() : new_name(action);
                    if (action["value"] != "" && text.empty()) return _L("This name cannot be used.");
                    step.value = utf(text);
                    wxString names;
                    for (size_t i = 0; i < std::min<size_t>(parts.size(), 5); ++i) names += (i ? ", " : "") + clean(volumes[parts[i]]->name);
                    if (parts.size() > 5) names += wxString::Format(" +%d", int(parts.size()) - 5);
                    step.title  = _L("Merge into one part");
                    step.detail = names;
                    if (!text.empty()) step.detail += "; " + wxString::Format(_L("new name: %s"), text);
                    if (!object->brim_points.empty()) {
                        step.careful = true;
                        step.detail += " (" + _L("their brim ears are lost") + ")";
                    }
                    const auto own = [&](int part) { auto config = volumes[part]->config.get(); config.erase("extruder"); return config; };
                    const auto set_for = [&](const Json &other, int part) { return std::count(other["parts"].begin(), other["parts"].end(), part) > 0; };
                    const bool set_apart = std::any_of(actions.begin(), actions.end(), [&](const Json &other) { // a setting that only some of them get
                        return other["type"] == "set" && about(other, chosen[0]) && std::any_of(parts.begin(), parts.end(), [&](int part) { return set_for(other, part) != set_for(other, parts[0]); });
                    });
                    if (set_apart || std::any_of(parts.begin(), parts.end(), [&](int part) { return own(part) != own(parts[0]); })) {
                        step.careful = true;
                        step.detail += " (" + wxString::Format(_L("they all get the settings of %s"), clean(volumes[parts[0]]->name)) + ")";
                    }
                } else if (action["value"] == "objects") {
                    if (std::none_of(parts.begin(), parts.end(), [&](int part) { return volumes[part]->is_model_part(); })) return _L("At least one solid part is needed for an object of its own.");
                    for (const auto &other : actions)
                        if (other["type"] == "kind" && about(other, chosen[0]) && std::any_of(parts.begin(), parts.end(), [&other](int part) { return std::count(other["parts"].begin(), other["parts"].end(), part) > 0; }))
                            return _L("Split or merge in a separate order: another step in this proposal is about the same object.");
                    Step &step  = add(chosen[0], parts[0]);
                    step.type   = "detach";
                    together(step);
                    step.detail = _L("becomes an object of its own");
                } else if (action["value"] == "" || action["value"] == "parts") {
                    for (int part : parts) {
                        if (!volumes[part]->is_splittable()) return wxString::Format(_L("%s cannot be split any further."), clean(volumes[part]->name));
                        Step &step  = add(chosen[0], part);
                        step.type   = "splitpart";
                        step.reason = type;
                        step.detail = _L("split into its loose pieces");
                        if (!object->brim_points.empty()) {
                            step.careful = true;
                            step.detail += " (" + _L("their brim ears are lost") + ")";
                        }
                    }
                } else
                    return _L("It is not clear how to split.");
                if (type != "copy")
                    for (int part : parts)
                        if (!taken.insert({chosen[0], part}).second) return _L("The proposal contains a step twice.");
            } else if (type == "split" || type == "merge") {
                const bool merge = type == "merge";
                if (merge && chosen.size() < 2) return _L("At least two objects are needed to merge them.");
                std::set<int> homes;
                for (int index : chosen) {
                    const auto object = objects[index];
                    if (object->is_cut()) return _L("Objects with cut connectors are not supported.");
                    if (object->instances.size() != 1) return _L("An object with several copies cannot be split or merged.");
                    for (const auto &other : actions) {
                        static const std::set<std::string> fits = {"set", "filament", "move", "rename", "mirror", "rotate", "scale", "align", "distribute", "units", "repair", "simplify", "smooth"};
                        const auto about = other["objects"].get<std::vector<int>>();
                        if (&other != &action && std::find(about.begin(), about.end(), index) != about.end() && !fits.count(other["type"]))
                            return _L("Split or merge in a separate order: another step in this proposal is about the same object.");
                    }
                    homes.insert(p->get_partplate_list().find_instance_belongs(index, 0));
                }
                if (merge) {
                    if (homes.size() > 1) return _L("These objects are on different plates. Move them to one plate first.");
                    // "Take the small one away from the large one": the first one stays, and the others become holes in it.
                    const bool away = action["setting"] == "subtract";
                    if (!away && action["setting"] != "") return _L("It is not clear how to merge.");
                    // Bambu Studio puts everything back on the plate before it merges, so what floats is joined here.
                    const bool floats = std::any_of(actions.begin(), actions.end(), [&](const Json &other) {
                        const auto words = split_words(other["setting"]);
                        return std::any_of(chosen.begin(), chosen.end(), [&](int index) { return about(other, index); }) &&
                               ((other["type"] == "move" && other["z"] != 0) || (other["type"] == "align" && std::any_of(words.begin(), words.end(), changes_height)));
                    });
                    if (away || floats) {
                        for (size_t i = 0; i < chosen.size(); ++i) {
                            const auto &volumes = objects[chosen[i]]->volumes;
                            if (std::count(chosen.begin(), chosen.end(), chosen[i]) > 1) return _L("The proposal contains a step twice.");
                            if (away && i > 0 && std::any_of(volumes.begin(), volumes.end(), [](const ModelVolume *v) { return v->is_negative_volume(); }))
                                return wxString::Format(_L("%s has a hole of its own, so it cannot be taken away from another object."), object_name(chosen[i]));
                        }
                        const auto named = action["value"] != "" ? std::find(actions.begin(), actions.end(), action) : std::find_if(actions.begin(), actions.end(), [&](const Json &other) {
                            return other["type"] == "rename" && other["parts"].empty() && other["objects"].size() == 1 && std::count(chosen.begin(), chosen.end(), other["objects"][0].get<int>()); });
                        const wxString text = named == actions.end() ? wxString() : new_name(*named);
                        if (named != actions.end() && text.empty()) return _L("This name cannot be used.");
                        Step &step   = add(chosen[0], -1);
                        step.type    = "join";
                        step.reason  = away ? "subtract" : "merge";
                        step.hollow  = away;
                        step.objects = chosen;
                        step.value   = utf(text);
                        wxString names;
                        for (size_t i = 1; i < chosen.size(); ++i) {
                            step.ids.push_back(objects[chosen[i]]->id().id);
                            if (i <= 5) names += (i > 1 ? ", " : "") + object_name(chosen[i]);
                        }
                        if (chosen.size() > 6) names += wxString::Format(" +%d", int(chosen.size()) - 6);
                        step.detail = wxString::Format(away ? _L("take away %s") : _L("make one object with %s"), names);
                        if (!text.empty()) step.detail += "; " + wxString::Format(_L("new name: %s"), text);
                        const auto own = [&](int index) { auto config = objects[index]->config.get(); config.erase("extruder"); return config; };
                        if (!away && std::any_of(chosen.begin(), chosen.end(), [&](int index) { return !objects[index]->layer_config_ranges.empty() || !objects[index]->layer_height_profile.empty() || own(index) != own(chosen[0]); })) {
                            step.careful = true;
                            step.detail += " (" + _L("they get the same object settings, height ranges included") + ")";
                        }
                        continue;
                    }
                    Step &step   = add(-1, -1);
                    step.objects = chosen;
                    wxString names;
                    for (int index : chosen) {
                        step.ids.push_back(objects[index]->id().id);
                        if (step.ids.size() <= 5) names += (names.empty() ? "" : ", ") + object_name(index);
                    }
                    if (step.ids.size() > 5) names += wxString::Format(" +%d", int(step.ids.size()) - 5);
                    step.title  = _L("Merge into one object");
                    step.detail = names;
                    const auto named = action["value"] != "" ? std::find(actions.begin(), actions.end(), action) : std::find_if(actions.begin(), actions.end(), [&](const Json &other) {
                        return other["type"] == "rename" && other["parts"].empty() && other["objects"].size() == 1 && std::count(chosen.begin(), chosen.end(), other["objects"][0].get<int>()); });
                    if (named != actions.end()) {
                        const wxString text = new_name(*named);
                        if (text.empty()) return _L("This name cannot be used.");
                        step.value = utf(text);
                        step.detail += "; " + wxString::Format(_L("new name: %s"), text);
                    }
                    // One object has one set of these, so the others lose theirs.
                    const auto own = [&](int index) { auto config = objects[index]->config.get(); config.erase("extruder"); return config; };
                    if (std::any_of(chosen.begin(), chosen.end(), [&](int index) { return !objects[index]->layer_config_ranges.empty() || !objects[index]->layer_height_profile.empty() || own(index) != own(chosen[0]); })) {
                        step.careful = true;
                        step.detail += " (" + _L("they get the same object settings, height ranges included") + ")";
                    }
                    continue;
                }
                const bool to_parts = action["value"] == "parts";
                if (!to_parts && action["value"] != "" && action["value"] != "objects") return _L("It is not clear how to split.");
                for (int index : chosen) {
                    const auto &volumes = objects[index]->volumes;
                    const auto  solids  = std::count_if(volumes.begin(), volumes.end(), [](const ModelVolume *volume) { return volume->is_model_part(); });
                    if (to_parts ? volumes.size() != 1 || !volumes.front()->is_splittable() : volumes.size() == 1 ? !volumes.front()->is_splittable() : solids < 2)
                        return wxString::Format(_L("%s cannot be split any further."), object_name(index));
                    Step &step  = add(index, -1);
                    step.value  = to_parts ? "parts" : "objects";
                    step.detail = to_parts ? _L("split into parts") : _L("split into separate objects");
                    if (size_t(solids) != volumes.size()) { // Bambu Studio drops the others
                        step.careful = true;
                        step.detail += " (" + _L("modifiers and support blockers are lost") + ")";
                        if (std::any_of(volumes.begin(), volumes.end(), [](const ModelVolume *volume) { return volume->is_negative_volume(); })) step.detail += " (" + _L("negative parts are lost, so their holes close") + ")";
                    }
                    if (!to_parts && loses(*objects[index])) {
                        step.careful = true;
                        step.detail += " (" + _L("painted supports and seams, height ranges and a variable layer height are lost") + ")";
                    }
                }
            } else if (type == "cut") {
                const std::string side = action["setting"], what = action["value"];
                if ((side != "" && side != "x" && side != "y" && side != "z") || (what != "" && what != "pins" && what != "lower" && what != "upper")) return _L("It is not clear how to cut.");
                for (int index : chosen) {
                    const auto object = objects[index];
                    if (object->is_cut()) return _L("Objects with cut connectors are not supported.");
                    if (object->instances.size() != 1) return _L("An object with several copies cannot be cut.");
                    // The pieces are new objects, and the measures are those of the object as it is now.
                    for (const auto &other : actions) {
                        static const std::set<std::string> fits = {"set", "filament", "move", "cut"};
                        const auto about = other["objects"].get<std::vector<int>>();
                        if (std::find(about.begin(), about.end(), index) != about.end() && (!fits.count(other["type"]) || reshapes(other))) return _L("Cut in a separate order: another step in this proposal is about the same object.");
                    }
                    Step &step = add(index, -1);
                    step.axis   = side == "x" ? 0 : side == "y" ? 1 : 2;
                    step.value  = what;
                    const double size = object->instance_bounding_box(0).size()[step.axis];
                    step.amount = Vec3d(amount.x() == 0 ? size / 2 : amount.x(), 0, 0);
                    if (step.amount.x() < 0.2 || step.amount.x() > size - 0.2) return wxString::Format(_L("%s is %s mm there, so it cannot be cut at %s mm."), object_name(index), number(size), number(step.amount.x()));
                    for (const auto &other : steps) {
                        if (&other == &step || other.type != "cut" || other.object != index) continue;
                        if (other.axis != step.axis || !other.value.empty() || !what.empty()) return _L("Several cuts through one object have to run in the same direction, without pins and with all pieces kept.");
                        if (std::abs(other.amount.x() - step.amount.x()) < 0.2) return _L("The proposal contains a step twice.");
                    }
                    step.detail = wxString::Format(step.axis == 0 ? _L("cut at %s mm from the left") : step.axis == 1 ? _L("cut at %s mm from the front") : _L("cut at a height of %s mm"), number(step.amount.x()));
                    // The paint is put on the pieces again, but not always exactly. The cut tool asks about that as well.
                    if (object->is_mm_painted() || object->is_fuzzy_skin_painted() || object->is_fdm_support_painted() || object->is_seam_painted()) {
                        step.careful = true;
                        step.detail += " (" + _L("Painting may change") + ")";
                    }
                    if (what == "pins") {
                        if (!place_pins(*object, step)) return wxString::Format(_L("There is no room for connector pins in %s at that place."), object_name(index));
                        step.detail += ", " + (step.pins.size() == 1 ? wxString(_L("with 1 connector pin")) : wxString::Format(_L("with %d connector pins"), int(step.pins.size())));
                    } else if (what == "lower")
                        step.detail += ", " + (step.axis == 0 ? _L("only the left part stays") : step.axis == 1 ? _L("only the front part stays") : _L("only the lower part stays"));
                    else if (what == "upper")
                        step.detail += ", " + (step.axis == 0 ? _L("only the right part stays") : step.axis == 1 ? _L("only the back part stays") : _L("only the upper part stays"));
                }
            } else if (type == "support") {
                const std::string what = action["value"];
                if (what != "block" && what != "add" && what != "only" && what != "remove") return _L("It is not clear what should happen with the support.");
                if (chosen.size() != 1 && !parts.empty()) return _L("Overhangs have to belong to one object.");
                if (new_process && what != "remove") return _L("Change the profile first, and ask for support at a place after that.");
                for (int index : chosen) {
                    const auto object = objects[index];
                    if (object->is_cut()) return _L("Objects with cut connectors are not supported.");
                    // The value a setting has after this proposal.
                    auto setting = [&](const std::string &key) {
                        std::string value = short_value((object->config.has(key) ? object->config.opt_serialize(key) : print_config().opt_serialize(key)));
                        bool        own   = object->config.has(key);
                        for (const auto &other : actions) {
                            if (other["type"] != "set" || other["setting"] != key) continue;
                            const auto about = other["objects"].get<std::vector<int>>();
                            const bool mine  = std::find(about.begin(), about.end(), index) != about.end();
                            if (mine || (about.empty() && !own)) value = other["value"];
                            own |= mine;
                        }
                        return value;
                    };
                    // A setting that has to change along with it, as a step of its own.
                    auto also = [&](const std::string &key, const std::string &value, bool back = false) {
                        if (std::any_of(steps.begin(), steps.end(), [&](const Step &step) { return step.type == "set" && !step.reason.empty() && step.object == index && step.setting == key; })) return;
                        const std::string before = object->config.has(key) ? object->config.opt_serialize(key) : print_config().opt_serialize(key);
                        Step &step   = add(index, -1);
                        step.type    = "set";
                        step.reason  = type;
                        step.back    = back;
                        step.setting = key;
                        step.value   = value;
                        step.title   = setting_name(key) + " (" + object_name(index) + ")";
                        step.detail  = shown_value(key, before) + L" \x2192 " + shown_value(key, value);
                    };
                    // Volumes that are on their way out already are not counted again.
                    auto take_out = [&](std::vector<size_t> ids, bool careful = false) {
                        for (const auto &other : steps)
                            if (other.type == "support" && other.value == "remove" && other.object == index)
                                ids.erase(std::remove_if(ids.begin(), ids.end(), [&](size_t id) { return std::find(other.ids.begin(), other.ids.end(), id) != other.ids.end(); }), ids.end());
                        if (ids.empty()) return;
                        Step &step  = add(index, -1);
                        step.value  = "remove";
                        step.ids     = ids;
                        step.careful = careful;
                        step.detail = wxString::Format(_L("remove support blockers and enforcers (%d)"), int(ids.size()));
                    };
                    auto all_that = [&](const std::function<bool(const ModelVolume *)> &fits) {
                        std::vector<size_t> ids;
                        for (const auto volume : object->volumes)
                            if (fits(volume)) ids.push_back(volume->id().id);
                        return ids;
                    };
                    const std::string on = setting("enable_support"), kind = setting("support_type");
                    const bool        enabled = on == "1" || on == "true";
                    if (what == "remove") {
                        const auto ids = all_that(steers_support);
                        if (ids.empty()) return wxString::Format(_L("%s has no support blockers or enforcers."), object_name(index));
                        take_out(ids);
                        // Without its enforcers, manual support is no support at all. And what was switched on only for
                        // this support would now come everywhere.
                        const bool more = std::any_of(actions.begin(), actions.end(), [&](const Json &other) {
                            const auto about = other["objects"].get<std::vector<int>>();
                            return other["type"] == "support" && (other["value"] == "add" || other["value"] == "only") && std::find(about.begin(), about.end(), index) != about.end();
                        });
                        const auto change = support_change(*object);
                        if (more || !change || object->is_fdm_support_painted()) continue;
                        for (const auto &value : change->values) {
                            const bool asked = std::any_of(actions.begin(), actions.end(), [&](const Json &other) {
                                const auto about = other["objects"].get<std::vector<int>>();
                                return other["type"] == "set" && other["setting"] == value.key && std::find(about.begin(), about.end(), index) != about.end();
                            });
                            const std::string before = value.own ? value.before : print_config().opt_serialize(value.key);
                            if (!asked && value.key != "detect_overhang_wall" && still_so(*object, value) && before != value.after) also(value.key, before, true);
                        }
                        continue;
                    }
                    // The measurement is about the object as it stands now.
                    for (const auto &other : actions) {
                        const auto about = other["objects"].get<std::vector<int>>();
                        const bool same  = std::find(about.begin(), about.end(), index) != about.end() || (about.empty() && other["type"] == "orient");
                        if (same && (reshapes(other) || other["type"] == "remove" || other["type"] == "rotate" || other["type"] == "scale" || other["type"] == "mirror" || other["type"] == "orient"))
                            return _L("Change the object first, and ask for support at a place after that.");
                    }
                    const auto check = checks.find(object->id().id);
                    // An earlier step of the same order can have changed it.
                    if (Check now; check != checks.end() && (measured_shape(*object, now), !same_measured(now, check->second))) return _L("Change the object first, and ask for support at a place after that.");
                    if (check == checks.end() || check->second.row.contains("not_measured")) return wxString::Format(_L("%s could not be measured, so its overhangs are not known."), object_name(index));
                    const auto &overhangs = check->second.overhangs;
                    if (check->second.row.contains("overhangs_not_listed")) return wxString::Format(_L("%s could not be measured, so its overhangs are not known."), object_name(index));
                    if (parts.empty() && check->second.left_out) return wxString::Format(_L("%s has more overhangs than the assistant can handle at once. Choose the most important ones."), object_name(index));
                    if (overhangs.empty()) return wxString::Format(_L("%s has no overhangs that need support."), object_name(index));
                    if (what == "block" && !enabled) return _L("Support is off, so there is nothing to block.");
                    if (what == "only" || (what == "add" && !enabled)) {
                        // Without automatic support Bambu Studio only follows the enforcers.
                        if (!enabled) also("enable_support", "1");
                        if (const auto end = kind.find("(auto)"); end != std::string::npos) also("support_type", kind.substr(0, end) + "(manual)");
                    }
                    if (what == "only") take_out(all_that([](const ModelVolume *volume) { return volume->is_support_enforcer(); }));
                    std::vector<int> places = parts;
                    if (places.empty())
                        for (size_t i = 0; i < overhangs.size(); ++i) places.push_back(int(i));
                    for (int place : places) {
                        if (size_t(place) >= overhangs.size()) return _L("An overhang does not exist.");
                        const auto twin = std::find_if(steps.begin(), steps.end(), [&](const Step &step) { return step.type == "support" && step.object == index && step.value != "remove" && step.slot == place; });
                        if (twin != steps.end() && (twin->value == "block") != (what == "block")) return _L("It is not clear what should happen with the support.");
                        if (twin != steps.end()) continue;
                        if (what == "block") {
                            std::vector<size_t> ids;
                            bool                wider = false; // one of them is also about a place that was not asked for
                            for (const auto volume : object->volumes) {
                                if (!volume->is_support_enforcer() || !covers(*object, *volume, overhangs[place])) continue;
                                ids.push_back(volume->id().id);
                                for (size_t i = 0; i < overhangs.size(); ++i)
                                    wider |= std::find(places.begin(), places.end(), int(i)) == places.end() && covers(*object, *volume, overhangs[i]);
                            }
                            take_out(ids, wider);
                        }
                        // With tree support from the plate only, nothing would grow here.
                        const std::string plate_only = setting("support_on_build_plate_only");
                        if (what != "block" && overhangs[place].on_model && kind.rfind("tree", 0) == 0 && (plate_only == "1" || plate_only == "true")) {
                            also("support_on_build_plate_only", "0");
                            // Automatic support then also comes in other places on the model, so that is up to the user.
                            if (what == "add" && enabled && kind.find("(auto)") != std::string::npos)
                                for (auto &step : steps)
                                    if (step.object == index && step.setting == "support_on_build_plate_only") step.careful = true;
                        }
                        Step &step = add(index, -1);
                        step.value    = what == "block" ? "block" : "add";
                        step.overhang = overhangs[place];
                        step.slot     = place;
                        const wxString heights = number(step.overhang.from) + L" \x2013 " + number(step.overhang.to);
                        step.detail   = wxString::Format(what == "block" ? _L("no support at a height of %s mm (%s)") : _L("support at a height of %s mm (%s)"), heights, number(step.overhang.area) + L" mm\u00B2");
                    }
                }
            } else if (type == "profile") {
                const bool        process = action["setting"] == "process";
                std::string name = action["value"];
                if (action["setting"] == "color") {
                    const int slot = int(amount.x());
                    if (slot != amount.x() || slot < 1 || size_t(slot) > filaments.size()) return _L("That filament is not in the project.");
                    // The colour of a mixed filament follows from the ones in it.
                    std::string code;
                    if (!parse_assistant_colour(name, code) || wxGetApp().preset_bundle->is_mixed_filament(slot - 1))
                        return wxString::Format(_L("The assistant cannot change the setting %s."), _L("Color"));
                    steps.erase(std::remove_if(steps.begin(), steps.end(), [slot](const Step &other) { return other.type == "color" && other.slot == slot; }), steps.end());
                    const FilamentColour now = filament_colour(slot - 1);
                    if (now == plain_colour(code)) continue;
                    Json after = filaments[slot - 1];
                    after["color"] = code;
                    Step &step = add(-1, -1);
                    step.type      = "color";
                    step.slot      = slot;
                    step.value     = code;
                    step.title     = wxString::Format(_L("Filament %d"), slot);
                    step.detail    = _L("Color") + ": " + clean(now[0]) + L" \x2192 " + clean(code);
                    step.filaments = Json::array({filaments[slot - 1], after});
                    continue;
                }
                if (!process && action["setting"] != "filament") return _L("Only the process profile and filament profiles can be switched.");
                const int slot = process ? 0 : int(amount.x());
                if (!process && (slot != amount.x() || slot < 1 || size_t(slot) > filaments.size())) return _L("That filament is not in the project.");
                const auto names = profiles(process ? Preset::TYPE_PRINT : Preset::TYPE_FILAMENT);
                if (std::find(names.begin(), names.end(), name) == names.end()) {
                    // Providers make mistakes in what follows the @. The rest is enough if only one profile has it.
                    auto short_name = [](const std::string &text) { return text.substr(0, text.find(" @")); };
                    auto same       = [&](const std::string &other) { return short_name(other) == short_name(name); };
                    if (std::count_if(names.begin(), names.end(), same) == 1) name = *std::find_if(names.begin(), names.end(), same);
                }
                if (std::find(names.begin(), names.end(), name) == names.end()) return wxString::Format(_L("There is no profile %s for this printer."), clean(name));
                const std::string before = process ? wxGetApp().preset_bundle->prints.get_edited_preset().name : wxGetApp().preset_bundle->filament_presets[slot - 1];
                if (before == name) continue;
                Step &step = add(-1, -1);
                step.slot   = slot;
                step.value  = name;
                step.title  = process ? wxString(_L("Process profile")) : wxString::Format(_L("Filament %d"), slot);
                step.detail = clean(before) + L" \x2192 " + clean(name);
                if (!process) step.filaments = Json::array({filaments[slot - 1]});
            } else if (type == "info") {
                const auto key = std::find(info_keys().begin(), info_keys().end(), action["setting"].get<std::string>());
                if (key == info_keys().end()) return wxString::Format(_L("The assistant cannot change the setting %s."), clean(action["setting"].get<std::string>()));
                if (writes_info()) return writes_info_text();
                const size_t      index = key - info_keys().begin();
                const bool        name  = index % 2 == 0;
                const std::string text  = AssistantInfo::trimmed(action["value"].get<std::string>());
                if (utf(text).length() > (name ? 120 : 10000)) return wxString::Format(_L("The text for %s is too long."), info_title(index));
                const std::string value = name ? utf(clean(text, 120)) : AssistantInfo::to_html(text), now = info_texts(p)[index];
                steps.erase(std::remove_if(steps.begin(), steps.end(), [&](const Step &other) { return other.type == "info" && other.setting == *key; }), steps.end());
                if (value == now) continue;
                Step &step   = add(-1, -1);
                step.setting = *key;
                step.value   = value;
                step.title   = info_title(index);
                step.detail  = text.empty() ? _L("removed") : utf(text);
                // Only the user can tell whether those may go.
                if (!name && AssistantInfo::has_picture(now)) {
                    step.careful = true;
                    step.detail += "\n" + _L("The pictures in the old text go away.");
                }
                if (!name && AssistantInfo::has_link(now)) {
                    step.careful = true;
                    step.detail += "\n" + _L("The links in the old text go away.");
                }
            } else if (type == "bed") {
                // Another plate can be opened in the same order.
                int target = plate->get_index();
                for (const auto &other : actions)
                    if (other["type"] == "plate") target = int(other["x"].get<double>()) - 1;
                const bool        exists = target >= 0 && target < p->get_partplate_list().get_plate_count();
                const std::string name = action["value"], before = exists ? bed_type(p, target) : bed_key(wxGetApp().preset_bundle->project_config.opt_enum<BedType>("curr_bed_type"));
                const auto        names = bed_types(p);
                if (std::find(names.begin(), names.end(), name) == names.end()) return wxString::Format(_L("The plate type %s does not suit this printer."), clean(name));
                if (before == name) continue;
                Step &step = add(-1, -1);
                step.value  = name;
                step.slot   = exists ? target + 1 : 0;
                step.title  = exists && p->get_partplate_list().get_plate(target)->get_bed_type() != btDefault ? wxString::Format(_L("Plate type of plate %d"), target + 1) : _L("Plate type");
                step.detail = shown_value("curr_bed_type", before) + L" \x2192 " + shown_value("curr_bed_type", name);
            } else if (type == "plate") {
                const int  count  = p->get_partplate_list().get_plate_count();
                const int  target = amount.x() == 0 ? new_plate : int(amount.x()); // more than there are: a new one
                if (amount.x() != std::floor(amount.x()) || target < 1 || target > last_plate + 1) return wxString::Format(_L("That plate does not exist. The number of plates is %d."), count);
                if (target > int(PartPlateList::MAX_PLATES_COUNT)) return _L("No more plates can be added.");
                last_plate = std::max(last_plate, target);
                if (target <= count && p->get_partplate_list().is_locked(target - 1)) return _L("That plate is locked.");
                if (chosen.empty()) {
                    if (target <= count && target == plate->get_index() + 1) continue;
                    Step &step = add(-1, -1);
                    step.slot   = target;
                    step.title  = target > count ? _L("Add a plate") : _L("Go to plate");
                    step.detail = plate_text(step, count);
                }
                for (int index : chosen) {
                    if (objects[index]->instances.empty() || p->get_partplate_list().find_instance_belongs(index, 0) == target - 1) continue;
                    Step &step = add(index, -1);
                    step.slot   = target;
                    step.detail = plate_text(step, count);
                }
            } else if (type == "pause" || type == "swap") {
                const bool pause = type == "pause";
                if (new_layers) return _L("Change the layer height or the profile first, and ask for a pause or filament change after that.");
                if (new_place) return _L("Open the plate first, and ask for a pause or filament change after that.");
                const std::vector<double> tops    = layer_tops(p);
                // y is the number of a layer, z a height that has to be finished first.
                size_t layer = 0;
                const bool everywhere = amount.y() == 0 && amount.z() == 0;
                if (!everywhere) {
                    if (tops.empty()) return _L("The layers are only known after slicing. Slice first and then ask again.");
                    if (amount.y() > 0) layer = amount.y() == std::floor(amount.y()) ? size_t(amount.y()) - 1 : 0;
                    else layer = std::upper_bound(tops.begin(), tops.end(), amount.z() + 0.001) - tops.begin();
                    if (layer < 1 || layer >= tops.size()) return wxString::Format(_L("That is possible from layer 2 up to layer %d."), int(tops.size()));
                }
                auto place = [&tops](size_t index) { return wxString::Format(_L("before layer %d, at %s mm"), int(index) + 1, comma(utf(float_to_string_decimal_point(rounded(tops[index - 1]))))); };
                if (action["value"] == "remove") {
                    const auto kind = pause ? CustomGCode::PausePrint : CustomGCode::ToolChange;
                    const auto rest = std::remove_if(changes.begin(), changes.end(), [&](const CustomGCode::Item &item) { return item.type == kind && (everywhere || std::abs(item.print_z - tops[layer]) < 0.01); });
                    const int  hits = int(changes.end() - rest);
                    changes.erase(rest, changes.end());
                    if (!hits) return pause ? _L("There is no pause there.") : _L("There is no filament change there.");
                    Step &step = add(-1, -1);
                    step.value  = "remove";
                    step.amount = Vec3d(0, 0, everywhere ? 0 : tops[layer]);
                    step.title  = pause ? _L("Remove pause") : _L("Remove filament change");
                    step.detail = !everywhere ? place(layer) : hits == 1 ? wxString(_L("the only one on this plate")) : wxString::Format(_L("all %d on this plate"), hits);
                    continue;
                }
                if (everywhere) return _L("It is not clear at which layer or height.");
                if (plate->get_real_print_seq() == PrintSequence::ByObject) return _L("This is not possible when printing by object.");
                if (plate->get_spiral_vase_mode()) return _L("This is not possible with spiral vase.");
                const int slot = pause ? 0 : int(amount.x());
                // A layer has room for one change.
                const auto there = std::find_if(changes.begin(), changes.end(), [&](const CustomGCode::Item &item) { return std::abs(item.print_z - tops[layer]) < 0.01; });
                if (there != changes.end()) {
                    if (there->type != CustomGCode::PausePrint && there->type != CustomGCode::ToolChange) return _L("That layer already has custom G-code.");
                    if ((there->type == CustomGCode::PausePrint) != pause)
                        return pause ? _L("That layer already has a filament change. Choose another layer, or remove it first.") : _L("That layer already has a pause. Choose another layer, or remove it first.");
                    if (pause || there->extruder == slot) continue; // already so
                }
                if (pause) {
                    if (wxGetApp().preset_bundle->printers.get_edited_preset().config.opt_string("machine_pause_gcode").empty()) return _L("This printer has no pause.");
                } else {
                    if (slot != amount.x() || slot < 1 || size_t(slot) > filaments.size()) return _L("That filament is not in the project.");
                    if (!CustomGCode::tool_changes_active(wxGetApp().preset_bundle->project_config) || plate->get_extruders_without_support().size() > 1)
                        return _L("A filament change at a layer is only possible if the rest of the plate is printed with one filament.");
                }
                Step &step = add(-1, -1);
                step.slot   = slot;
                step.amount = Vec3d(0, 0, tops[layer]);
                step.title  = pause ? wxString(_L("Pause")) : wxString::Format(_L("Change to filament %d"), slot);
                step.detail = place(layer);
                if (there != changes.end()) step.detail += wxString::Format(_L(", instead of filament %d"), there->extruder);
                if (there != changes.end()) changes.erase(there);
                changes.push_back({tops[layer], pause ? CustomGCode::PausePrint : CustomGCode::ToolChange, slot, std::string(), std::string()});
                if (!pause) step.filaments = Json::array({filaments[slot - 1]});
            } else if (type == "mirror") {
                const std::string side = action["setting"];
                if (side != "x" && side != "y" && side != "z") return _L("It is not clear in which direction to mirror.");
                for (int index : chosen) for (int part : parts.empty() ? std::vector<int>{-1} : parts) {
                    if (objects[index]->is_cut()) return _L("Objects with cut connectors are not supported.");
                    if (objects[index]->instances.empty()) return _L("An object does not exist.");
                    Step &step  = add(index, part);
                    step.axis   = side[0] - 'x';
                    step.amount = Vec3d::Ones() - 2 * Vec3d::Unit(step.axis);
                    step.detail = step.axis == 0 ? _L("mirror left and right") : step.axis == 1 ? _L("mirror front and back") : _L("mirror top and bottom");
                }
            } else if (type == "rotate" || type == "scale" || type == "move") {
                for (int index : chosen) for (int part : parts.empty() ? std::vector<int>{-1} : parts) {
                    const auto object = objects[index];
                    if (object->is_cut() && type == "scale") return _L("Objects with cut connectors cannot be scaled.");
                    if (object->instances.empty()) return _L("An object does not exist.");
                    Step &step = add(index, part);
                    if (type == "scale") {
                        const std::string unit = action["value"];
                        const bool        in_mm = unit == "mm" || unit == "mm even";
                        // What happens to the parts of an object changes its size, so that is only known later.
                        const bool        sure = std::none_of(actions.begin(), actions.end(), [&](const Json &other) { return &other != &action && about(other, index) && (reshapes(other) || other["type"] == "remove" || other["type"] == "units"); });
                        if (in_mm) { // the new size, 0: as it is
                            Transform3d turned = Transform3d::Identity();
                            for (size_t i = 0; i + 1 < steps.size(); ++i)
                                if (steps[i].object == index && (steps[i].part < 0 || steps[i].part == part) && (steps[i].type == "rotate" || steps[i].type == "scale" || steps[i].type == "mirror")) turned = transform(steps[i], Vec3d::Zero()) * turned;
                            Vec3d now = box_of(*object, part < 0 ? std::vector<const ModelVolume *>() : std::vector<const ModelVolume *>{object->volumes[part]}, turned).size();
                            for (const auto &other : actions) // other units come first
                                if (const auto unit = AssistantParts::unit(other["value"]); other["type"] == "units" && about(other, index) && unit && AssistantParts::converted(*object->volumes[std::max(0, part)], *unit) == unit->back &&
                                                                                            (other["parts"].empty() || std::count(other["parts"].begin(), other["parts"].end(), std::max(0, part))))
                                    now *= unit->factor;
                            if (amount.minCoeff() < 0 || amount.isZero() || now.minCoeff() < 0.001) return _L("No size was given.");
                            step.size   = amount;
                            step.even   = unit == "mm even";
                            step.amount = percentages(step, now);
                            if (sure && (step.amount - Vec3d::Constant(100)).cwiseAbs().maxCoeff() < 0.01) { steps.pop_back(); continue; } // already so
                        } else if (!unit.empty())
                            return _L("No size was given.");
                        if (!in_mm && step.amount.y() == 0 && step.amount.z() == 0) step.amount = Vec3d::Constant(amount.x());
                        if (step.amount.minCoeff() < 1 || step.amount.maxCoeff() > 10000) return _L("Scaling is possible from 1% to 10000%.");
                        // As it will be after the earlier steps of this proposal.
                        Transform3d placed = object->instances.front()->get_matrix();
                        if (part >= 0) placed = placed * object->volumes[part]->get_matrix();
                        const bool  skewed = Geometry::Transformation(placed).has_skew();
                        for (size_t i = 0; i + 1 < steps.size(); ++i)
                            if (steps[i].object == index && (steps[i].part < 0 || steps[i].part == part) && (steps[i].type == "rotate" || steps[i].type == "scale" || steps[i].type == "mirror")) placed = transform(steps[i], Vec3d::Zero()) * placed;
                        if (!skewed && Geometry::Transformation(transform(step, Vec3d::Zero()) * placed).has_skew())
                            return wxString::Format(_L("%s is rotated and can only be scaled equally in all directions."), step.title);
                        if (in_mm) {
                            Transform3d turned = Transform3d::Identity();
                            for (const auto &other : steps)
                                if (other.object == index && (other.part < 0 || other.part == part) && (other.type == "rotate" || other.type == "scale" || other.type == "mirror")) turned = transform(other, Vec3d::Zero()) * turned;
                            const Vec3d size = box_of(*object, part < 0 ? std::vector<const ModelVolume *>() : std::vector<const ModelVolume *>{object->volumes[part]}, turned).size();
                            wxString asked;
                            for (int axis = 0; axis < 3; ++axis)
                                if (amount[axis] > 0) asked += (asked.empty() ? "" : ", ") + wxString("XYZ"[axis]) + " " + number(amount[axis]) + " mm";
                            step.detail = wxString::Format(_L("new size %s"), !sure ? asked : number(size.x()) + L" \x00D7 " + number(size.y()) + L" \x00D7 " + number(size.z()) + " mm");
                        } else
                        step.detail = step.amount.x() == step.amount.y() && step.amount.y() == step.amount.z() ? wxString::Format(_L("scale to %s%%"), number(step.amount.x())) :
                                      wxString::Format(_L("scale X to %s%%, Y to %s%%, Z to %s%%"), number(step.amount.x()), number(step.amount.y()), number(step.amount.z()));
                    } else {
                        const bool turns = type == "rotate";
                        if (!turns && part < 0 && !joined(index)) step.amount.z() = 0;
                        if (step.amount.isZero()) return turns ? _L("No rotation was given.") : _L("No movement was given.");
                        if (step.amount.cwiseAbs().maxCoeff() > (turns ? 360 : 2000)) return turns ? _L("Rotating is possible up to 360 degrees.") : _L("That is too far to move.");
                        wxString text;
                        for (int axis = 0; axis < 3; ++axis)
                            if (step.amount[axis] != 0)
                                text += (text.empty() ? "" : ", ") + wxString("XYZ"[axis]) + " " + (step.amount[axis] > 0 ? "+" : "") + number(step.amount[axis]) + (turns ? wxString(L"\x00B0") : wxString(" mm"));
                        step.detail = wxString::Format(turns ? _L("rotate %s") : _L("move %s"), text);
                    }
                }
            } else if (type == "align") {
                const std::string where = action["setting"], what = action["value"];
                const auto        words = split_words(where);
                if (words.empty() || (what != "" && what != "plate") || std::any_of(words.begin(), words.end(), [](const std::string &word) { return std::count(align_words().begin(), align_words().end(), word) == 0; })) return _L("It is not clear how to align.");
                const bool higher = std::any_of(words.begin(), words.end(), changes_height);
                if (std::set<int>(chosen.begin(), chosen.end()).size() != chosen.size() || std::set<int>(parts.begin(), parts.end()).size() != parts.size()) return _L("The proposal contains a step twice.");
                if (!parts.empty()) {
                    const auto  object  = objects[chosen[0]];
                    const auto &volumes = object->volumes;
                    if (what == "plate") return _L("Parts are aligned with each other. To move the whole object, ask for the object.");
                    if (object->instances.empty()) return _L("An object does not exist.");
                    // One part goes to the rest of the object, several go to the first one.
                    std::vector<size_t> beside;
                    if (parts.size() > 1) beside.push_back(volumes[parts[0]]->id().id);
                    else
                        for (size_t i = 0; i < volumes.size(); ++i)
                            if (volumes[i]->is_model_part() && int(i) != parts[0]) beside.push_back(volumes[i]->id().id);
                    if (beside.empty()) return _L("There is nothing to align this with.");
                    for (size_t i = parts.size() > 1 ? 1 : 0; i < parts.size(); ++i) {
                        Step &step  = add(chosen[0], parts[i]);
                        step.value  = where;
                        step.beside = beside;
                        step.detail = align_text(where) + ", " + wxString::Format(_L("compared with %s"), parts.size() > 1 ? clean(volumes[parts[0]]->name) : object_name(chosen[0]));
                    }
                    continue;
                }
                std::set<int> homes;
                for (int index : chosen) {
                    if (objects[index]->instances.size() != 1) return _L("An object with several copies cannot be aligned.");
                    if (higher && !joined(index)) return _L("An object cannot float above the plate. Ask to make them one object as well.");
                    homes.insert(p->get_partplate_list().find_instance_belongs(index, 0));
                }
                const bool on_plate = what == "plate";
                if (on_plate ? higher : chosen.size() < 2) return _L("There is nothing to align this with.");
                if (homes.size() > 1) return _L("These objects are on different plates. Move them to one plate first.");
                // On the plate they go as a group, so they keep their places among each other.
                for (size_t i = on_plate ? 0 : 1; i < (on_plate ? 1 : chosen.size()); ++i) {
                    Step &step    = add(chosen[i], -1);
                    step.value    = where;
                    step.on_plate = on_plate;
                    step.objects  = on_plate ? chosen : std::vector<int>{chosen[0], chosen[i]};
                    if (on_plate)
                        for (int index : chosen) step.ids.push_back(objects[index]->id().id);
                    else {
                        step.ids    = {objects[chosen[i]]->id().id};
                        step.beside = {objects[chosen[0]]->id().id};
                    }
                    if (on_plate && chosen.size() > 1) step.title = wxString::Format(_L("%d objects"), int(chosen.size()));
                    step.detail = align_text(where) + ", " + (on_plate ? _L("on the plate") : wxString::Format(_L("compared with %s"), object_name(chosen[0])));
                }
            } else if (type == "kind") {
                const std::string what = action["value"];
                const auto        kind = part_kind(what);
                if (!kind) return _L("It is not clear what the part should become.");
                if (chosen.size() != 1 || parts.empty()) return _L("Only a part of an object can become negative. To take one object away from another, ask for that.");
                for (int part : parts) {
                    const auto volume = objects[chosen[0]]->volumes[part];
                    if (volume->type() == *kind) continue; // already so
                    if (volume->is_svg() && what.rfind("support", 0) == 0) return _L("It is not clear what the part should become."); // as in the menu of Bambu Studio
                    Step &step  = add(chosen[0], part);
                    step.value  = what;
                    step.detail = what == "solid" ? _L("becomes solid") : what == "negative" ? _L("becomes negative, so it takes material away") : what == "modifier" ? _L("becomes a modifier") :
                                  _L("Change type") + ": " + (what == "support blocker" ? _L("Support Blocker") : _L("Support Enforcer"));
                }
            } else if (type == "distribute") {
                const std::string where = action["setting"];
                const int         axis  = where == "x" ? 0 : where == "y" ? 1 : where == "z" ? 2 : -1;
                const auto       &which = parts.empty() ? chosen : parts;
                if (axis < 0 || amount.x() < 0 || amount.x() > 1000) return _L("It is not clear how to distribute.");
                if (std::set<int>(which.begin(), which.end()).size() != which.size()) return _L("The proposal contains a step twice.");
                if (which.size() < (amount.x() > 0 ? 2u : 3u)) return _L("At least three objects or parts are needed for equal space between them, or two with a given space.");
                if (parts.empty()) {
                    std::set<int> homes;
                    for (int index : chosen) {
                        if (objects[index]->instances.size() != 1) return _L("An object with several copies cannot be aligned.");
                        homes.insert(p->get_partplate_list().find_instance_belongs(index, 0));
                    }
                    if (axis == 2 && !std::all_of(chosen.begin(), chosen.end(), joined)) return _L("An object cannot float above the plate. Ask to make them one object as well.");
                    if (homes.size() > 1) return _L("These objects are on different plates. Move them to one plate first.");
                }
                Step &step  = add(chosen[0], -1);
                step.axis   = axis;
                step.amount = Vec3d(amount.x(), 0, 0);
                step.parts  = parts;
                if (parts.empty()) step.objects = chosen;
                for (int one : which) step.ids.push_back(parts.empty() ? objects[one]->id().id : objects[chosen[0]]->volumes[one]->id().id);
                step.title  = parts.empty() ? wxString::Format(_L("%d objects"), int(which.size())) : parts_text(int(which.size()));
                step.detail = axis == 0 ? _L("equal space from left to right") : axis == 1 ? _L("equal space from front to back") : _L("equal space from bottom to top");
                if (amount.x() > 0) step.detail += ", " + number(amount.x()) + " mm";
            } else if (type == "printable") {
                const std::string what = action["value"];
                if (what != "on" && what != "off") return _L("It is not clear whether this should be printed.");
                for (int index : chosen) {
                    const auto &instances = objects[index]->instances;
                    if (std::all_of(instances.begin(), instances.end(), [&](const ModelInstance *instance) { return instance->printable == (what == "on"); })) continue; // already so
                    Step &step  = add(index, -1);
                    step.value  = what;
                    step.detail = what == "on" ? _L("will be printed") : _L("stays on the plate, but is not printed");
                }
            } else if (type == "repair" || type == "simplify" || type == "smooth" || type == "units") {
                if (type == "repair" && !is_windows10()) return _L("Repairing a model only works on Windows.");
                const double percent = amount.x() == 0 ? 50 : amount.x();
                if (type == "simplify" && (percent < 1 || percent > 95)) return _L("From 1 to 95 percent of the triangles can stay.");
                const auto unit = AssistantParts::unit(action["value"]);
                if (type == "units" && !unit) return _L("It is not clear in which unit the model was made.");
                const size_t earlier = steps.size();
                wxString     useless; // why nothing had to happen
                for (int index : chosen) {
                    const auto object = objects[index];
                    if (object->is_cut()) return _L("Objects with cut connectors are not supported.");
                    std::vector<const ModelVolume *> about;
                    for (size_t i = 0; i < object->volumes.size(); ++i)
                        if (parts.empty() || std::count(parts.begin(), parts.end(), int(i))) about.push_back(object->volumes[i]);
                    const wxString name  = parts.empty() ? object_name(index) : clean(about.front()->name);
                    const bool     paint = std::any_of(about.begin(), about.end(), [](const ModelVolume *part) { return AssistantParts::painted(*part); });
                    size_t         now = 0, then = 0;
                    for (const auto part : about) { // as many as there are after the steps before this one
                        if (!triangles_of.count(part)) triangles_of[part] = part->mesh().facets_count();
                        now += triangles_of[part];
                        then += AssistantParts::simplified(triangles_of[part], percent);
                    }
                    const size_t before = steps.size();
                    if (std::any_of(steps.begin(), steps.end(), [&](const Step &step) { return step.type == type && step.object == index && (step.part < 0 || parts.empty() || std::count(parts.begin(), parts.end(), step.part)); }))
                        return _L("The proposal contains a step twice.");
                    wxString detail;
                    if (type == "repair") {
                        int errors = 0;
                        for (const auto part : about) errors += errors_of(*part);
                        if (!errors) { useless = wxString::Format(_L("%s has no errors that need repair."), name); continue; }
                        detail = wxString::Format(_L("repair the model (%d errors)"), errors);
                    } else if (type == "simplify") {
                        if (then >= now) { useless = wxString::Format(_L("%s has too few triangles to make it simpler."), name); continue; }
                        detail = wxString::Format(_L("from %d to about %d triangles"), int(now), int(then));
                    } else if (type == "smooth") {
                        smoothed += now * 4;
                        if (now * 4 > 1000000 || smoothed > 4000000) return wxString::Format(_L("%s would get too many triangles. Make it simpler first."), name);
                        detail = wxString::Format(_L("smoother and rounder, from %d to %d triangles"), int(now), int(now * 4));
                    } else {
                        if (std::all_of(about.begin(), about.end(), [&](const ModelVolume *part) { return AssistantParts::converted(*part, *unit) != unit->back; })) continue; // already so
                        const Vec3d size = box_of(*object, about).size() * unit->factor;
                        if (size.maxCoeff() > 5000 || size.maxCoeff() < 0.1) return wxString::Format(_L("%s would become %s mm, so that is not the right unit."), name, number(size.maxCoeff()));
                        const wxString other = unit->inches ? _L("inches") : _L("metres");
                        detail = wxString::Format(unit->back ? _L("from mm back to %s") : _L("from %s to mm"), other) + ", " + number(size.x()) + L" \x00D7 " + number(size.y()) + L" \x00D7 " + number(size.z()) + " mm";
                    }
                    for (int part : parts.empty() ? std::vector<int>{-1} : parts) {
                        Step &step   = add(index, part);
                        step.setting = type;
                        step.value   = action["value"];
                        step.amount  = Vec3d(percent, 0, 0);
                        step.detail  = parts.size() < 2 ? detail : type == "repair" ? wxString(_L("repair the model")) : type == "simplify" ? wxString::Format(_L("keep %s%% of the triangles"), number(percent)) : detail;
                        step.careful = paint && type != "units";
                        if (step.careful) step.detail += " (" + _L("Painting may change") + ")";
                        if (type == "units" && !object->brim_points.empty()) {
                            step.careful = true;
                            step.detail += " (" + _L("their brim ears are lost") + ")";
                        }
                    }
                    if (steps.size() > before && (type == "simplify" || type == "smooth"))
                        for (const auto part : about) triangles_of[part] = type == "smooth" ? triangles_of[part] * 4 : AssistantParts::simplified(triangles_of[part], percent);
                }
                if (steps.size() == earlier && !useless.empty()) return useless;
            } else if (type == "retext") {
                if (chosen.size() != 1 || parts.size() > 1) return _L("The text of one part can be changed at a time.");
                const auto     object = objects[chosen[0]];
                const int      part   = parts.empty() ? (object->volumes.size() == 1 ? 0 : -1) : parts[0];
                const wxString text   = wxString(utf(action["value"].get<std::string>())).Trim().Trim(false);
                if (part < 0) return _L("It is not clear which text should change.");
                if (text.empty() || text.length() > 60 || clean(utf(text)) != text) return _L("This text cannot be used.");
                const auto        volume = object->volumes[part];
                const std::string before = volume->is_text() ? volume->get_text_info().m_text : volume->name;
                if (before == utf(text)) continue; // already so
                // How wide the object is there, as seen along the text.
                BoundingBoxf3 room;
                for (const auto other : object->volumes)
                    if (other != volume && other->is_model_part()) room.merge(other->mesh().transformed_bounding_box(volume->get_matrix().inverse() * other->get_matrix()));
                // The middle of the text stays, so the nearest side counts.
                const double middle  = volume->mesh().bounding_box().center().x();
                const auto   changed = AssistantParts::change_text(*volume, before, utf(text), room.defined ? 1.92 * std::min(middle - room.min.x(), room.max.x() - middle) : 0.);
                if (!changed) return wxString::Format(_L("%s is not a text that can be changed here. Remove it and add a new text instead."), clean(volume->name));
                Step &step  = add(chosen[0], part);
                step.value  = utf(text);
                step.mesh   = std::make_shared<TriangleMesh>(changed->mesh);
                step.title  = clean(before);
                step.detail = wxString::Format(_L("text \"%s\""), text);
                if (changed->smaller < 0.995) step.detail += ", " + wxString::Format(_L("letters at %s%% of their size, so that it fits"), number(changed->smaller * 100));
            } else if (type == "copy" && action["value"] == "fill") {
                if (chosen.size() != 1) return _L("The plate can be filled with copies of one object.");
                const auto object = objects[chosen[0]];
                if (object->is_cut()) return _L("Objects with cut connectors are not supported.");
                if (!is_printable(*object)) return _L("This object is set to not printable, so the plate cannot be filled with it.");
                if (std::any_of(steps.begin(), steps.end(), [](const Step &step) { return step.type == "fill"; })) return _L("The plate can be filled with copies of one object.");
                const int home = p->get_partplate_list().find_instance_belongs(chosen[0], 0);
                if (home >= 0 && home < p->get_partplate_list().get_plate_count() && p->get_partplate_list().is_locked(home)) return _L("That plate is locked.");
                Step &step  = add(chosen[0], -1);
                step.type   = "fill";
                step.reason = type;
                step.ids    = {object->id().id};
                step.detail = _L("fill the plate with copies");
            } else if (type == "copy") {
                const int copies = int(amount.x());
                if (copies != amount.x() || copies < 1 || (copied += copies * chosen.size()) > 50) return _L("1 to 50 copies can be added at once.");
                for (int index : chosen) {
                    if (objects[index]->is_cut()) return _L("Objects with cut connectors are not supported.");
                    Step &step  = add(index, -1);
                    if (action["value"] == "plates") {
                        step.slot   = last_plate + 1;
                        last_plate += copies;
                        new_plate   = last_plate + 1;
                        if (last_plate > int(PartPlateList::MAX_PLATES_COUNT)) return _L("That many plates cannot be added.");
                    }
                    step.detail = plate_text(step, 0);
                }
            } else {
                Step &step = add(-1, -1);
                step.objects = chosen;
                if (type == "orient") {
                    for (int index : step.objects) step.ids.push_back(objects[index]->id().id);
                    // Bambu Studio skips what is on a locked plate. An object that also goes to another plate is not there anymore.
                    auto locked = [&](int index) {
                        const int  home  = p->get_partplate_list().find_instance_belongs(index, 0);
                        const bool leaves = std::any_of(actions.begin(), actions.end(), [index](const Json &other) {
                            const auto about = other["objects"].get<std::vector<int>>();
                            return other["type"] == "plate" && std::find(about.begin(), about.end(), index) != about.end();
                        });
                        return !leaves && home >= 0 && home < p->get_partplate_list().get_plate_count() && p->get_partplate_list().is_locked(home);
                    };
                    int stay = 0;
                    for (size_t i = 0; step.objects.empty() && i < objects.size(); ++i) stay += locked(int(i));
                    if (std::any_of(step.objects.begin(), step.objects.end(), locked) || (stay > 0 && stay == int(objects.size()))) return _L("That plate is locked.");
                    // Bambu Studio would orient all the others instead.
                    if (!step.objects.empty() && std::none_of(step.objects.begin(), step.objects.end(), [&](int index) { return objects[index]->printable; }))
                        return _L("What is set to not printable cannot be oriented automatically.");
                    step.title = _L("Auto orient");
                    if (step.objects.size() == 1) step.detail = object_name(step.objects[0]);
                    else step.detail = step.objects.empty() && !stay ? wxString(_L("all objects")) : wxString::Format(_L("%d objects"), step.objects.empty() ? int(objects.size()) - stay : int(step.objects.size()));
                } else if (type == "arrange") {
                    // With another plate in the same proposal that one is open by then, and a locked one is refused already.
                    if (!new_place && plate->is_locked()) return _L("That plate is locked.");
                    step.title  = _L("Arrange");
                    step.detail = _L("current plate");
                } else if (type == "save" || type == "export") {
                    // Always the whole project, and never a name or a folder of the provider: the window of the app asks for them.
                    if (!chosen.empty() || !parts.empty()) return _L("Only the whole project can be saved or exported here. Select the objects and use the File menu for a part of it.");
                    if (type == "save") {
                        step.title  = _L("Save project");
                        step.detail = _L("You choose where in the save window");
                    } else {
                        step.value = action["value"].get<std::string>();
                        std::transform(step.value.begin(), step.value.end(), step.value.begin(), [](unsigned char c) { return char(std::tolower(c)); });
                        if (export_kind(step.value).empty()) return _L("This kind of export is not known.");
                        // Bambu Studio names each file after its object, so a name with a folder in it would end up elsewhere.
                        if (step.value == "stls")
                            if (const wxString name = bad_file_name(p); !name.empty()) return wxString::Format(_L("The name of %s has characters that the name of a file cannot have. Rename it first."), name);
                        step.title  = _L("Export");
                        step.detail = wxString::Format(_L("%s, you choose where in the save window"), export_kind(step.value));
                    }
                } else
                    step.title = _L("Slice");
            }
            if (steps.size() > 200) return _L("These are too many changes at once.");
        }

        for (auto &[number, variant] : variants) {
            variant.type  = "compare";
            variant.title = wxString::Format(_L("Variant %d"), int(steps.size()) + 1);
            steps.push_back(variant);
        }
        if (comparing) return {};

        // The page stays empty without these two.
        if (std::any_of(steps.begin(), steps.end(), [](const Step &step) { return step.type == "info"; })) {
            auto texts = info_texts(p);
            for (const auto &step : steps)
                for (size_t i = 0; i < texts.size(); ++i)
                    if (step.type == "info" && step.setting == info_keys()[i]) texts[i] = step.value;
            if (texts[0].empty() || texts[1].empty()) return _L("The Project tab needs both a model name and a description.");
        }

        if (!keeps_solid(p, steps)) return _L("At least one solid part has to remain.");
        // A removed object or part cannot be changed as well.
        steps.erase(std::remove_if(steps.begin(), steps.end(), [&](const Step &step) { // parts of an object that goes as a whole
            const auto gone = removed.find(step.object);
            return step.type == "remove" && step.part >= 0 && gone != removed.end() && gone->second.empty(); }), steps.end());
        for (const auto &step : steps) {
            if (step.type == "remove") continue;
            std::vector<int> touched = step.objects;
            touched.push_back(step.object);
            for (int index : touched) {
                const auto gone = removed.find(index);
                if (gone != removed.end() && (gone->second.empty() || gone->second.count(step.part) || std::any_of(step.parts.begin(), step.parts.end(), [&](int part) { return gone->second.count(part) > 0; }))) return _L("The proposal changes something that is also removed.");
            }
            for (const auto &other : steps) // support blockers and enforcers that go
                if (step.part >= 0 && other.type == "support" && other.value == "remove" && other.object == step.object && std::count(other.ids.begin(), other.ids.end(), objects[step.object]->volumes[step.part]->id().id))
                    return _L("The proposal changes something that is also removed.");
        }
        // The app has a fixed order: remove, change, copy, orient, arrange, slice.
        // What has to change along with the support wins from the same setting elsewhere in the proposal.
        const auto needed = steps;
        steps.erase(std::remove_if(steps.begin(), steps.end(), [&needed](const Step &step) {
            return step.type == "set" && step.reason.empty() && std::any_of(needed.begin(), needed.end(), [&step](const Step &other) { return other.type == "set" && !other.reason.empty() && other.object == step.object && other.setting == step.setting; });
        }), steps.end());
        static const std::vector<std::string> order = {"remove", "profile", "set", "filament", "support", "rotate", "scale", "move", "mirror", "rename", "range", "pause", "swap", "bed", "cut", "split", "merge", "copy", "plate", "design", "orient", "fill", "arrange", "slice", "save", "export"};
        auto rank = [](const Step &step) {
            if (adds_part(step.type)) return std::ptrdiff_t(3); // after a filament for the whole object
            if (step.type == "color" || step.type == "info") return std::ptrdiff_t(1);
            static const std::set<std::string> changes = {"align", "kind", "distribute", "printable", "repair", "simplify", "smooth", "units", "retext"};
            if (changes.count(step.type)) return std::ptrdiff_t(2);
            if (step.type == "join") return std::ptrdiff_t(3);
            const auto position = std::find(order.begin(), order.end(), step.type) - order.begin();
            return position >= 2 && position <= 10 ? 2 : position == 12 ? 11 : position == 15 || position == 16 ? 14 : position; // changes keep the order in which they were proposed
        };
        // An object finds its place after it got its size, because turning and scaling put it back on the plate.
        // Other units come before any size, and what makes parts or takes them together after everything about those parts.
        auto turn = [&](const Step &step) -> std::ptrdiff_t {
            if (step.type == "retext") return 2; // was made in the units that the part has now
            if (step.type == "units") return 3;
            if (step.type == "filament" && step.part < 0) return 3; // before that of its parts
            if (step.type == "set" && step.fresh >= 0) return 7;
            if (step.type == "copypart") return 8;
            if (step.type == "splitpart") return 9;
            if (step.type == "fuse") return 10;
            if (step.type == "detach") return 11;
            return rank(step) * 2 + (step.part < 0 && step.parts.empty() && (step.type == "move" || step.type == "align" || step.type == "distribute") ? 1 : 0);
        };
        std::stable_sort(steps.begin(), steps.end(), [&](const Step &a, const Step &b) { return turn(a) < turn(b); });
        for (const char *once : {"orient", "arrange", "slice", "save"})
            if (std::count_if(steps.begin(), steps.end(), [once](const Step &step) { return step.type == once; }) > 1) return _L("The proposal contains a step twice.");
        for (const auto &step : steps)
            if (step.type == "export" && std::count_if(steps.begin(), steps.end(), [&step](const Step &other) { return other.type == "export" && other.value == step.value; }) > 1)
                return _L("The proposal contains a step twice.");
        // A sliced file or G-code needs a result that belongs to the project as it is by then. Slicing again is quick
        // when nothing changed. Slicing counts as part of the export when deciding whether the user ordered it.
        const auto first_export = std::find_if(steps.begin(), steps.end(), [](const Step &step) { return step.needs_slice(); });
        if (first_export != steps.end()) {
            // Another plate is open by then, and "the current plate" would no longer be the one the user had in mind.
            const bool elsewhere = std::any_of(steps.begin(), steps.end(), [&](const Step &step) { return step.type == "fill" && p->get_partplate_list().find_instance_belongs(step.object, 0) != p->get_partplate_list().get_curr_plate_index(); });
            if (new_place || elsewhere)
                return _L("Export the sliced file or the G-code separately, after the objects are on their plates.");
            const auto slice = std::find_if(steps.begin(), steps.end(), [](const Step &step) { return step.type == "slice"; });
            if (slice != steps.end()) slice->reason = "export";
            else {
                Step added;
                added.type   = "slice";
                added.title  = _L("Slice");
                added.reason = "export";
                // Before saving as well, so that the order stays slice, save, export.
                steps.insert(std::find_if(steps.begin(), steps.end(), [](const Step &step) { return step.saves(); }), added);
            }
        }
        return {};
    }

    // The place on the current plate closest to the middle where something of this size keeps its distance from the
    // other objects.
    static std::optional<Vec2d> free_place(Plater *p, double width, double height)
    {
        const double        gap   = 5;
        const auto          plate = p->get_partplate_list().get_curr_plate();
        const BoundingBoxf3 area  = plate->get_build_volume();
        std::vector<BoundingBoxf3> taken = plate->get_exclude_areas();
        for (const auto object : p->model().objects)
            for (size_t i = 0; i < object->instances.size(); ++i) taken.push_back(object->instance_bounding_box(i));
        for (const auto volume : p->get_view3D_canvas3D()->get_volumes().volumes)
            if (volume->is_wipe_tower) taken.push_back(volume->transformed_bounding_box()); // the prime tower, where it is now
        const Vec2d        middle(area.center().x(), area.center().y());
        std::vector<Vec2d> places;
        for (double x = area.min.x() + width / 2; x <= area.max.x() - width / 2; x += 5)
            for (double y = area.min.y() + height / 2; y <= area.max.y() - height / 2; y += 5) places.emplace_back(x, y);
        places.push_back(middle);
        std::stable_sort(places.begin(), places.end(), [&middle](const Vec2d &a, const Vec2d &b) { return (a - middle).squaredNorm() < (b - middle).squaredNorm(); });
        for (const Vec2d &place : places)
            if (std::none_of(taken.begin(), taken.end(), [&](const BoundingBoxf3 &other) {
                    return place.x() + width / 2 + gap > other.min.x() && place.x() - width / 2 - gap < other.max.x() && place.y() + height / 2 + gap > other.min.y() && place.y() - height / 2 - gap < other.max.y(); }))
                return place;
        return {};
    }

    // An object of its own at a free place, as ObjectList::load_mesh_object() does it.
    static bool add_shape(Plater *p, const Step &step)
    {
        BoundingBoxf3 size = step.mesh->bounding_box();
        if (step.base) size.merge(step.base->bounding_box());
        for (const auto &[mesh, slot] : step.also) size.merge(mesh->bounding_box());
        const auto place = free_place(p, size.size().x(), size.size().y());
        if (!place) return false;
        auto       &model  = p->model();
        ModelObject *object = model.add_object();
        object->name        = utf(step.title);
        object->add_instance();
        object->config.set_key_value("extruder", new ConfigOptionInt(step.base ? step.base_slot : std::max(1, step.slot)));
        if (step.base) object->add_volume(*step.base)->name = utf(_L("plate"));
        auto volume  = object->add_volume(TriangleMesh(*step.mesh), step.hollow ? ModelVolumeType::NEGATIVE_VOLUME : ModelVolumeType::MODEL_PART);
        volume->name = step.base ? step.value : object->name;
        if (step.base && step.slot && !step.hollow) volume->config.set_key_value("extruder", new ConfigOptionInt(step.slot));
        for (size_t i = 0; i < step.also.size(); ++i) {
            auto more  = object->add_volume(TriangleMesh(*step.also[i].first));
            more->name = object->name + " " + std::to_string(i + 2);
            more->config.set_key_value("extruder", new ConfigOptionInt(step.also[i].second));
        }
        object->sort_volumes(true);
        put_down(p, object, *place);
        return true;
    }

    // The last object of the project, with its parts, gets its place and appears in the list.
    static void put_down(Plater *p, ModelObject *object, const Vec2d &place, const std::vector<Geometry::Transformation> &earlier = {}, const std::vector<bool> &printable = {})
    {
        object->invalidate_bounding_box();
        const BoundingBoxf3 box = object->raw_mesh_bounding_box();
        object->translate(-box.center());
        Slic3r::save_object_mesh(*object);
        object->instances[0]->set_offset(Vec3d(place.x(), place.y(), -object->origin_translation.z()));
        for (size_t i = 0; i < earlier.size(); ++i) {
            if (i > 0) object->add_instance();
            object->instances[i]->set_transformation(earlier[i]);
            object->instances[i]->printable = printable[i];
        }
        object->invalidate_bounding_box();
        object->ensure_on_bed();
        p->model().set_assembly_pos(object);
        p->ensure_model_object_volume_assemble_initialized(object);
        wxGetApp().obj_list()->paste_objects_into_list({p->model().objects.size() - 1});
    }

    // The settings of a part itself, besides its filament.
    static DynamicPrintConfig own_settings(const ModelVolume &volume)
    {
        DynamicPrintConfig own = volume.config.get();
        own.erase("extruder");
        return own;
    }

    // What stays the same if a drawing is made again.
    struct Earlier
    {
        std::string name; DynamicPrintConfig config; t_layer_config_ranges ranges; std::vector<double> layers; std::vector<Geometry::Transformation> places; std::vector<bool> printable;
        struct Part { std::string in_drawing, name; DynamicPrintConfig config; }; // in_drawing: see names_in()
        std::vector<Part> parts;
    };

    static bool add_drawing(Plater *p, const Step &step, const Earlier *earlier)
    {
        for (int i = 0; i < step.times; ++i) {
            const Vec3d size  = step.drawing->box.size();
            const auto  place = earlier ? std::optional<Vec2d>(Vec2d::Zero()) : free_place(p, size.x(), size.y());
            if (!place) return false;
            const auto  &parts  = step.drawing->parts;
            ModelObject *object = p->model().add_object();
            object->name        = earlier && step.value.empty() ? earlier->name : utf(step.title);
            object->add_instance();
            if (earlier) {
                object->config.assign_config(earlier->config);
                for (const auto &[range, config] : earlier->ranges) object->layer_config_ranges[range].assign_config(config);
                if (!earlier->layers.empty()) object->layer_height_profile.set(earlier->layers);
            }
            object->config.set_key_value("extruder", new ConfigOptionInt(parts.front().slot()));
            const auto names = part_names(parts, object->name);
            for (size_t k = 0; k < parts.size(); ++k) {
                auto volume  = object->add_volume(TriangleMesh(parts[k].mesh));
                volume->name = names[k];
                for (size_t n = 0; earlier && n < earlier->parts.size(); ++n) {
                    const auto &old = earlier->parts[n];
                    if (old.in_drawing != names[k] && (parts.size() > 1 || earlier->parts.size() > 1)) continue;
                    volume->config.assign_config(old.config);
                    if (parts.size() > 1) volume->name = old.name;
                }
                if (parts.size() > 1) volume->config.set_key_value("extruder", new ConfigOptionInt(parts[k].slot()));
            }
            if (earlier) put_down(p, object, *place, earlier->places, earlier->printable);
            else put_down(p, object, *place);
            if (i > 0 || step.pieces.dump().size() > 15000) continue;
            auto                    &known = drawings();
            std::vector<std::string> meshes;
            known.erase(std::remove_if(known.begin(), known.end(), [&](const Drawing &drawing) { return drawing.parts.size() == parts.size() && parts_in(*object, drawing, meshes); }), known.end()); // the same model
            Drawing drawing{{}, step.pieces};
            for (size_t k = 0; k < parts.size(); ++k)
                drawing.parts.push_back({object->volumes[k]->mesh().facets_count(), mesh_of(*object->volumes[k]), object->volumes[k]->get_matrix(), parts[k].key});
            known.push_back(std::move(drawing));
            if (known.size() > 50) known.erase(known.begin()); // the oldest
        }
        return true;
    }

    // ---- An order in several rounds -----------------------------------------------------------
    // The numbers that an order uses: those of the project, and after them what the order itself adds, in the order in
    // which that comes. A number stays the same during the whole order, also when something before it goes away.
    class Numbers
    {
        struct Row { size_t id; std::vector<ModelVolume *> parts; bool redrawn = false; };
        std::vector<Row> m_rows;

        static ModelObject *find(const ModelObjectPtrs &objects, size_t id)
        {
            const auto object = std::find_if(objects.begin(), objects.end(), [id](const ModelObject *one) { return one->id().id == id; });
            return object == objects.end() ? nullptr : *object;
        }
        template<class T> static void by_age(std::vector<T *> &added) { std::sort(added.begin(), added.end(), [](const T *a, const T *b) { return a->id().id < b->id().id; }); }

    public:
        explicit Numbers(const Model &model)
        {
            for (const auto object : model.objects) m_rows.push_back({object->id().id, object->volumes});
        }

        // Before the steps are carried out, because a new part can get the address of one that went away.
        void expect(const std::vector<Step> &steps, const ModelObjectPtrs &objects)
        {
            for (const auto &step : steps) {
                if (step.object < 0 || size_t(step.object) >= objects.size()) continue;
                const auto object = objects[step.object];
                const auto row    = std::find_if(m_rows.begin(), m_rows.end(), [object](const Row &one) { return one.id == object->id().id; });
                if (row == m_rows.end()) continue;
                if (step.drawing) row->redrawn = true;
                auto forget = [&](int part) { if (size_t(part) < object->volumes.size()) std::replace(row->parts.begin(), row->parts.end(), object->volumes[part], static_cast<ModelVolume *>(nullptr)); };
                if ((step.type == "remove" || step.type == "splitpart") && step.part >= 0) forget(step.part);
                if (step.type == "fuse" || step.type == "detach")
                    for (int part : step.parts) forget(part);
            }
        }

        // After the steps were carried out.
        void update(const Model &model)
        {
            std::vector<ModelObject *> added;
            for (const auto object : model.objects)
                if (std::none_of(m_rows.begin(), m_rows.end(), [object](const Row &row) { return row.id == object->id().id; })) added.push_back(object);
            by_age(added);
            auto next = added.begin();
            for (auto &row : m_rows) {
                if (row.redrawn && next != added.end()) { // the new drawing takes the place of the old one
                    row = {(*next)->id().id, (*next)->volumes};
                    ++next;
                    continue;
                }
                const auto object = find(model.objects, row.id);
                std::vector<ModelVolume *> parts;
                if (object)
                    for (const auto part : object->volumes)
                        if (!std::count(row.parts.begin(), row.parts.end(), part)) parts.push_back(part);
                by_age(parts);
                for (auto &part : row.parts)
                    if (!object || !std::count(object->volumes.begin(), object->volumes.end(), part)) part = nullptr;
                row.parts.insert(row.parts.end(), parts.begin(), parts.end());
            }
            for (; next != added.end(); ++next) m_rows.push_back({(*next)->id().id, (*next)->volumes});
        }

        // Turns the numbers into the indices of this moment. What is not there yet comes after everything that is.
        // Returns false if something went away in an earlier round.
        bool translate(Json &actions, const ModelObjectPtrs &objects) const
        {
            static const std::set<std::string> other_parts = {"text", "logo", "shape", "design", "support"}; // filaments or overhangs
            for (auto &action : actions) {
                const Row   *row    = nullptr;
                ModelObject *object = nullptr;
                for (auto &number : action["objects"]) {
                    const size_t n = number.get<size_t>();
                    if (n >= m_rows.size()) { number = objects.size() + (n - m_rows.size()); continue; }
                    row    = &m_rows[n];
                    object = find(objects, row->id);
                    if (!object) return false;
                    number = std::find(objects.begin(), objects.end(), object) - objects.begin();
                }
                if (!object || action["objects"].size() != 1 || other_parts.count(action["type"])) continue;
                for (auto &number : action["parts"]) {
                    const size_t n = number.get<size_t>();
                    if (n >= row->parts.size()) { number = object->volumes.size() + (n - row->parts.size()); continue; }
                    const auto part = std::find(object->volumes.begin(), object->volumes.end(), row->parts[n]);
                    if (!row->parts[n] || part == object->volumes.end()) return false;
                    number = part - object->volumes.begin();
                }
            }
            return true;
        }
    };

    // The actions in the order for rounds: first the model, then what is outside the undo history, and what runs on its own last.
    static Json in_turns(const Json &actions)
    {
        auto turn = [](const Json &action) {
            const std::string type = action["type"];
            if (type == "set" && action["setting"] == "layer_height" && !action["objects"].empty()) return -1; // a height range keeps it
            if (type == "save" || type == "export") return 4;
            if (type == "slice") return 3;
            if (type == "orient" || type == "arrange" || (type == "copy" && action["value"] == "fill")) return 2;
            return type == "profile" || type == "bed" || type == "info" || type == "pause" || type == "swap" || (type == "set" && action["objects"].empty()) ? 1 : 0;
        };
        std::vector<Json> sorted(actions.begin(), actions.end());
        std::stable_sort(sorted.begin(), sorted.end(), [&turn](const Json &a, const Json &b) { return turn(a) < turn(b); });
        return sorted;
    }

    // What plan() refuses because of two actions that would end up in different rounds, where it does not see them together.
    static wxString not_in_turns(const Json &actions)
    {
        auto any = [&actions](const auto &test) { return std::any_of(actions.begin(), actions.end(), test); };
        const bool profile = any([](const Json &a) { return a["type"] == "profile" && a["x"] == 0; });
        const bool height  = any([](const Json &a) { return a["type"] == "set" && a["setting"] == "layer_height" && a["objects"].empty(); });
        if ((profile || height) && any([](const Json &a) { return a["type"] == "range" && a["setting"] != "layer_height"; })) return _L("Change the layer height or the profile first, and ask for a height range after that.");
        // 50 in one order, also when its actions are carried out one after the other: every copy takes a moment in the window.
        double copies = 0;
        for (const auto &a : actions)
            if (a["type"] == "copy" && a["value"] != "fill") copies += a["x"].get<double>() * std::max<size_t>(1, a["parts"].empty() ? a["objects"].size() : a["parts"].size());
        if (copies > 50) return _L("1 to 50 copies can be added at once.");
        if (profile && any([](const Json &a) { return a["type"] == "support" && a["value"] != "remove"; })) return _L("Change the profile first, and ask for support at a place after that.");
        if (any([](const Json &a) { return a["type"] == "plate" || (a["type"] == "copy" && a["value"] == "fill"); }) &&
            any([](const Json &a) { Step step; step.type = a["type"]; step.value = a["value"]; return step.needs_slice(); }))
            return _L("Export the sliced file or the G-code separately, after the objects are on their plates.");
        return {};
    }

    // Takes as many actions off the start of rest as go together, and turns them into steps. Returns why that is not
    // possible. Nothing in here may need a confirmation, because the rest can only be checked once this is carried out.
    static wxString next_round(Plater *p, const Numbers &numbers, Json &rest, std::vector<Step> &steps, const Checks &checks)
    {
        wxString   why;
        const Json objects = capture_objects(p); // nothing changes in here
        steps.clear();
        for (size_t n = rest.size(); n > 0; --n) {
            Json some = Json::array();
            for (size_t i = 0; i < n; ++i) some.push_back(rest[i]);
            steps.clear();
            why = numbers.translate(some, p->model().objects) ? plan(p, some, steps, checks, &objects) : _L("An object does not exist.");
            if (!why.empty()) continue;
            if (std::any_of(steps.begin(), steps.end(), [&](const Step &step) { return step.careful || step.type == "compare" || (n < rest.size() && (step.runs_later() || !step.changes_model())); })) {
                why = _L("Add this in a separate order: another step in this proposal is about the same object.");
                continue;
            }
            rest.erase(rest.begin(), rest.begin() + n);
            if (!steps.empty() || rest.empty()) return {};
            n = rest.size() + 1; // these were already so
        }
        steps.clear();
        return why;
    }

    // Carries out the steps that change the model at once, as one step of the undo history.
    // Returns what went wrong. The project can be halfway then, so it has to be undone.
    static wxString change_model(Plater *p, const std::vector<Step> &steps)
    {
        auto  list    = wxGetApp().obj_list();
        auto &objects = p->model().objects;
        auto  index_of = [&objects](const ModelObject *object) { return size_t(std::find(objects.begin(), objects.end(), object) - objects.begin()); };

        // Removing comes first and shifts every index, so remember what the others are about. It can also give an
        // object other coordinates, and takes away what tells which settings came with its support.
        struct Before { Vec3d offset; SupportChange support; };
        std::map<ModelObject *, Before> before;
        for (const auto &step : steps) {
            if (step.object < 0 || (step.type != "support" && step.type != "set" && step.type != "copy" && step.type != "cut")) continue;
            const auto object = objects[step.object];
            if (before.count(object) || object->instances.empty()) continue;
            const auto change = support_change(*object);
            before[object]    = {object->instances.front()->get_offset(), change ? *change : SupportChange()};
        }
        struct Target { const Step *step; ModelObject *object; ModelVolume *part; };
        std::vector<Target>        targets;
        std::vector<ItemForDelete> items;
        std::map<const Step *, Earlier> redrawn;
        for (const auto &step : steps) {
            if (step.runs_later() || !step.changes_model()) continue;
            if (step.drawing) {
                if (step.object >= 0) { // the new one takes its place
                    const auto object = objects[step.object];
                    auto      &old    = redrawn[&step];
                    old.name          = object->name;
                    old.config        = object->config.get();
                    old.ranges        = object->layer_config_ranges;
                    std::vector<size_t> found;
                    if (const Drawing *drawing = drawn(*object, found)) {
                        const auto names = names_in(*object, *drawing, found);
                        for (size_t i = 0; i < names.size(); ++i) old.parts.push_back({names[i], object->volumes[i]->name, own_settings(*object->volumes[i])});
                    }
                    if (same_height(*object, *step.drawing)) old.layers = object->layer_height_profile.get();
                    const Vec3d middle = object->raw_mesh_bounding_box().center(); // not where the object has its zero if parts are gone
                    for (const auto instance : object->instances) {
                        Geometry::Transformation place = instance->get_transformation();
                        place.set_offset(place.get_offset() + place.get_matrix_no_offset().linear() * middle);
                        old.places.push_back(place);
                        old.printable.push_back(instance->printable);
                    }
                    items.emplace_back(itObject, step.object, -1);
                }
                targets.push_back({&step, nullptr, nullptr});
            } else if (step.type == "remove")
                items.emplace_back(step.part >= 0 ? itVolume : itObject, step.object, step.part);
            else if (step.type == "support" && step.value == "remove") {
                for (size_t i = 0; i < objects[step.object]->volumes.size(); ++i)
                    if (std::find(step.ids.begin(), step.ids.end(), objects[step.object]->volumes[i]->id().id) != step.ids.end()) items.emplace_back(itVolume, step.object, int(i));
            } else
                targets.push_back({&step, step.object >= 0 ? objects[step.object] : nullptr, step.part >= 0 ? objects[step.object]->volumes[step.part] : nullptr});
        }
        if (items.empty() && targets.empty()) return {};

        list->cancel_item_editing(); // rows of the list can go
        Plater::TakeSnapshot snapshot(p, "AI-assistent");
        // Bambu Studio takes an object away as soon as nothing solid is left in it, so this comes first.
        for (const auto &target : targets)
            if (target.step->type == "kind" && target.step->value == "solid") target.part->set_type(ModelVolumeType::MODEL_PART);
        if (!items.empty()) {
            std::sort(items.begin(), items.end(), [](const ItemForDelete &a, const ItemForDelete &b) { return std::tie(a.obj_idx, a.sub_obj_idx) < std::tie(b.obj_idx, b.sub_obj_idx); });
            items.erase(std::unique(items.begin(), items.end()), items.end()); // a support blocker can be removed by itself and with all support
            list->delete_from_model_and_list(items);
            p->update();
        }
        // Before plates are added, because that can move everything that is on them.
        for (const auto &[step, old] : redrawn) add_drawing(p, *step, &old);
        std::map<ModelObject *, Vec3d> moved;
        for (const auto &target : targets)
            if (target.step->type == "support") moved[target.object] = before[target.object].offset - target.object->instances.front()->get_offset();
        for (auto &[object, shift] : moved) shift.z() = 0;

        std::set<ModelObject *>    changed, extended, remeshed;
        // By mesh and percentage: the mesh itself, so that its address stays its own, and what it became.
        std::map<std::pair<const TriangleMesh *, double>, std::pair<std::shared_ptr<const TriangleMesh>, indexed_triangle_set>> simplified;
        std::vector<ModelObject *> detached; // in the order in which they were added, as the object list needs them
        std::vector<ModelObject *> joined;
        std::map<ModelObject *, std::vector<ModelVolume *>> fresh; // the parts that were added
        std::vector<std::pair<ModelObject *, ModelVolume *>> fused, moved_out; // are in another part or another object now
        bool                    colours = false;
        // A part gets another id as soon as its model changes, so they are looked up now.
        std::map<size_t, ModelVolume *> known_parts;
        for (const auto object : objects)
            for (const auto volume : object->volumes) known_parts[volume->id().id] = volume;
        auto volumes_of = [&known_parts](const std::vector<size_t> &ids, const ModelObject &object) { // in the order of the step
            std::vector<ModelVolume *> found;
            for (const size_t id : ids)
                if (const auto part = known_parts.find(id); part != known_parts.end() && std::count(object.volumes.begin(), object.volumes.end(), part->second)) found.push_back(part->second);
            return found;
        };
        for (const auto &[step, object, part] : targets) {
            if (step->type == "copy" || step->type == "plate" || step->type == "cut" || step->type == "split" || step->type == "merge") continue;
            if (!object) continue; // a new one, see below
            changed.insert(object);
            if (step->type == "set" && (part || step->fresh >= 0)) {
                auto &added = fresh[object];
                if (!part && size_t(step->fresh) >= added.size()) return _L("A part does not exist.");
                ModelVolume *volume = part ? part : added[step->fresh];
                // The only part that is left goes by the settings of its object.
                const bool   grows  = std::any_of(targets.begin(), targets.end(), [object = object](const Target &other) { return other.object == object && adds_part(other.step->type); });
                const bool   whole  = object->volumes.size() == 1 && !grows;
                auto        &config = whole ? object->config : volume->config;
                if (step->drop) drop_setting(config, step->setting);
                else {
                    std::unique_ptr<ConfigOption> option(print_config().option(step->setting)->clone());
                    option->deserialize(step->value);
                    DynamicPrintConfig values;
                    values.set_key_value(step->setting, option.release());
                    std::set<std::string> asked;
                    for (const auto &other : targets)
                        if (other.object == object && other.part == part && other.step->type == "set" && other.step->fresh == step->fresh) asked.insert(other.step->setting);
                    add_linked(values, asked);
                    for (const auto &key : values.keys())
                        if (per_part(key)) config.set_key_value(key, values.option(key)->clone());
                }
                ObjectVolumeID id;
                id.object = object;
                id.volume = whole ? nullptr : volume;
                if (part && (whole || object->volumes.size() > 1)) list->object_config_options_changed(id); // the list does not know the others yet, and shows their settings then
            } else if (step->type == "set" && step->drop) {
                drop_setting(object->config, step->setting);
                auto &known = before[object].support.values; // the choice of the user from now on
                known.erase(std::remove_if(known.begin(), known.end(), [&](const SupportChange::Value &value) { return value.key == step->setting; }), known.end());
                ObjectVolumeID id;
                id.object = object;
                list->object_config_options_changed(id);
            } else if (step->type == "printable") {
                for (auto instance : object->instances) instance->printable = step->value == "on";
                const size_t index = index_of(object);
                list->GetModel()->SetObjectPrintableState(step->value == "on" ? piPrintable : piUnprintable, list->GetModel()->GetItemById(int(index)));
                p->get_view3D_canvas3D()->update_instance_printable_state_for_objects({index});
            } else if (step->type == "repair") {
                ProgressDialog dialog(_L("Repairing model object"), "", 100, wxGetApp().mainframe, wxPD_AUTO_HIDE | wxPD_APP_MODAL | wxPD_CAN_ABORT | wxPD_SHOW_PERCENT);
                std::string    problem;
                const int      place    = part ? int(std::find(object->volumes.begin(), object->volumes.end(), part) - object->volumes.begin()) : -1;
                const bool     finished = fix_model_by_win10_sdk_gui(*object, place, dialog, wxString::Format(_L("Repair object: %s"), step->title), problem);
                dialog.Update(100, "");
                if (!finished) return cancelled();
                if (!problem.empty()) return _L("The model could not be repaired.") + " " + _(problem);
                remeshed.insert(object);
            } else if (step->type == "simplify" || step->type == "smooth" || step->type == "units") {
                if (step->type == "simplify") { // copies have the same mesh, which has to be done once
                    std::vector<ModelVolume *>                                     about;
                    std::map<std::pair<const TriangleMesh *, double>, std::shared_ptr<const TriangleMesh>> todo;
                    for (auto volume : object->volumes)
                        if (!part || volume == part) {
                            about.push_back(volume);
                            const std::pair<const TriangleMesh *, double> key(&volume->mesh(), step->amount.x());
                            if (!simplified.count(key)) todo[key] = volume->get_mesh_shared_ptr();
                        }
                    decltype(simplified) fresh_meshes;
                    size_t               at = 0;
                    const Outcome        outcome = todo.empty() ? Outcome::Done : in_background(p, _L("Simplify model"), [&](const auto &check, const auto &progress) {
                            for (const auto &[key, mesh] : todo) {
                                fresh_meshes[key] = {mesh, AssistantParts::simplified(*mesh, key.second, check, [&](int percent) { progress(int((at * 100 + percent) / todo.size())); })};
                                ++at;
                            }
                        });
                    if (outcome == Outcome::Cancelled) return cancelled();
                    if (outcome == Outcome::Failed) return wxString::Format(_L("%s could not be made simpler."), clean(object->name));
                    for (auto &[key, result] : fresh_meshes) simplified[key] = std::move(result);
                    for (auto volume : about)
                        if (const auto &result = simplified[{&volume->mesh(), step->amount.x()}].second; !result.indices.empty()) AssistantParts::replace_mesh(*volume, TriangleMesh(result));
                    remeshed.insert(object);
                    continue;
                }
                wxBusyCursor wait;
                for (auto volume : object->volumes) {
                    if (part && volume != part) continue;
                    if (step->type == "smooth") {
                        if (!AssistantParts::smooth(*volume)) return wxString::Format(_L("\"%s\" part's mesh contains errors. Please repair it first."), clean(volume->name));
                    } else if (const auto unit = AssistantParts::unit(step->value); AssistantParts::converted(*volume, *unit) == unit->back)
                        AssistantParts::convert(*volume, *unit);
                }
                if (step->type == "units") object->brim_points.clear(); // as Bambu Studio does
                remeshed.insert(object);
            } else if (step->type == "retext") {
                auto info = part->get_text_info();
                part->reset_extra_facets();
                part->set_mesh(TriangleMesh(*step->mesh));
                AssistantParts::new_mesh(*part);
                if (part->is_text()) {
                    info.m_text = info.text_configuration.text = step->value;
                    part->set_text_info(info);
                }
                part->name = step->value;
                if (object->volumes.size() > 1) {
                    const auto place = std::find(object->volumes.begin(), object->volumes.end(), part) - object->volumes.begin();
                    list->GetModel()->SetName(utf(step->value), list->GetModel()->GetVolumeItem(list->GetModel()->GetItemById(int(index_of(object))), int(place)));
                }
                remeshed.insert(object);
            } else if (step->type == "copypart") {
                Vec3d away(step->amount);
                if (away.isZero()) away.x() = box_of(*object, {part}).size().x() + 2;
                const Transform3d placed = object->instances.empty() ? Transform3d::Identity() : object->instances.front()->get_matrix();
                for (int i = 1; i <= step->times; ++i) {
                    const Vec3d shift = placed.linear().inverse() * Vec3d(away * i);
                    auto        copy  = object->add_volume(*part);
                    copy->set_new_unique_id(); // a copy starts with the identity of its original
                    copy->ensure_part_guid(true);
                    copy->set_offset(copy->get_offset() + shift);
                    copy->set_assemble_from_transform(Transform3d(Eigen::Translation3d(shift) * part->get_assemble_transformation().get_matrix()));
                }
                object->invalidate_bounding_box();
                object->ensure_on_bed();
                extended.insert(object);
                colours = true;
            } else if (step->type == "splitpart") {
                if (!AssistantParts::split(*object, *part, wxGetApp().preset_bundle->filament_presets.size())) return wxString::Format(_L("%s could not be split."), step->title);
                object->brim_points.clear(); // they go by the number of a part
                object->invalidate_bounding_box();
                extended.insert(object);
                remeshed.insert(object);
                colours = true;
            } else if (step->type == "fuse") {
                const auto parts = volumes_of(step->ids, *object);
                if (parts.size() != step->ids.size() || std::any_of(parts.begin(), parts.end(), [&](const ModelVolume *one) { return one->type() != parts[0]->type(); })) return _L("Only parts of the same kind can become one part.");
                auto merged = AssistantParts::merge(*object, parts, [&](const ModelVolume &one) { return slot_of(*object, one); });
                if (!step->value.empty()) merged->name = step->value;
                for (const auto one : parts) fused.emplace_back(object, one);
                extended.insert(object);
                remeshed.insert(object);
                colours = true;
            } else if (step->type == "detach") {
                const auto parts = volumes_of(step->ids, *object);
                if (parts.empty() || parts.size() != step->ids.size()) return _L("A part does not exist.");
                auto       other = p->model().add_object(*object); // with everything of the object, and then without its other parts
                // What works on these parts, such as a hole in them, belongs to both from now on.
                const auto works_on_them = [&](const ModelVolume *one) {
                    if (one->is_model_part()) return false;
                    const auto box = one->mesh().transformed_bounding_box(one->get_matrix());
                    return std::any_of(parts.begin(), parts.end(), [&](const ModelVolume *part) { return part->is_model_part() && box.intersects(part->mesh().transformed_bounding_box(part->get_matrix())); });
                };
                for (size_t i = object->volumes.size(); i-- > 0;)
                    if (std::find(parts.begin(), parts.end(), object->volumes[i]) == parts.end() && !works_on_them(object->volumes[i])) other->delete_volume(i);
                if (other->volumes.size() == 1) { // the only part goes by what its object says
                    other->config.apply(other->volumes.front()->config.get());
                    other->volumes.front()->config.reset();
                }
                other->name = parts.front()->name;
                other->input_file.clear();
                for (const auto one : parts) moved_out.emplace_back(object, one);
                detached.push_back(other);
                colours = true;
            } else if (step->type == "distribute") {
                std::vector<BoundingBoxf3> boxes;
                std::vector<ModelObject *> group;
                const auto                 parts = step->parts.empty() ? std::vector<ModelVolume *>() : volumes_of(step->ids, *object);
                for (const size_t id : step->ids)
                    for (const auto other : objects)
                        if (step->parts.empty() && other->id().id == id) group.push_back(other);
                for (const auto one : parts) boxes.push_back(box_of(*object, {one}));
                for (const auto other : group) boxes.push_back(box_of(*other));
                if (boxes.size() < 2 || boxes.size() != step->ids.size()) return _L("It is not clear how to distribute.");
                const auto shifts = equal_space(boxes, step->axis, step->amount.x());
                for (size_t i = 0; i < parts.size(); ++i) change_part(*object, *parts[i], Transform3d(Eigen::Translation3d(Vec3d(Vec3d::Unit(step->axis) * shifts[i]))));
                for (size_t i = 0; i < group.size(); ++i) {
                    group[i]->instances.front()->set_offset(group[i]->instances.front()->get_offset() + Vec3d::Unit(step->axis) * shifts[i]);
                    group[i]->invalidate_bounding_box();
                    changed.insert(group[i]);
                }
                if (!parts.empty()) {
                    object->invalidate_bounding_box();
                    object->ensure_on_bed();
                }
            } else if (step->type == "set") {
                std::unique_ptr<ConfigOption> option(print_config().option(step->setting)->clone());
                option->deserialize(step->value);
                DynamicPrintConfig values;
                values.set_key_value(step->setting, option.release());
                std::set<std::string> asked;
                for (const auto &other : targets)
                    if (other.object == object && other.step->type == "set" && !other.step->back) asked.insert(other.step->setting);
                add_linked(values, asked);
                auto &known = before[object].support.values;
                auto  value_of = [&known](const std::string &key) { return std::find_if(known.begin(), known.end(), [&key](const SupportChange::Value &value) { return value.key == key; }); };
                for (const auto &key : step->back ? std::vector<std::string>{step->setting, "detect_overhang_wall"} : values.keys()) {
                    auto old = value_of(key);
                    if (step->back) {
                        if (old == known.end() || !still_so(*object, *old) || (key != step->setting && step->setting != "enable_support")) continue;
                        if (old->own) {
                            std::unique_ptr<ConfigOption> earlier(print_config().option(key)->clone());
                            earlier->deserialize(old->before);
                            object->config.set_key_value(key, earlier.release());
                        } else
                            object->config.erase(key);
                        continue;
                    }
                    const bool        own  = object->config.has(key);
                    const std::string was  = own ? object->config.opt_serialize(key) : std::string();
                    object->config.set_key_value(key, values.option(key)->clone());
                    if (step->reason.empty()) { // the choice of the user from now on
                        if (old != known.end()) known.erase(old);
                    } else if (old == known.end()) known.push_back({key, own, was, object->config.opt_serialize(key)});
                    else old->after = object->config.opt_serialize(key);
                }
                ObjectVolumeID id;
                id.object = object;
                list->object_config_options_changed(id);
            } else if (step->type == "range") {
                const int index = int(index_of(object));
                // The settings page of a range that is selected points into the ranges, so first select the object itself.
                list->select_items(std::vector<ObjectVolumeID>{{object, nullptr}});
                set_range(*object, step->amount.y(), step->amount.z(), step->setting, step->value, list->get_default_layer_config(index));
                // The list shows the ranges below the object.
                const auto item = list->GetModel()->GetItemById(index);
                if (const auto old = list->GetModel()->GetLayerRootItem(item); old.IsOk()) list->GetModel()->Delete(old);
                list->add_layer_root_item(item);
            } else if (step->type == "rename") {
                const auto item = list->GetModel()->GetItemById(int(index_of(object)));
                const bool alone = object->volumes.size() == 1; // then it is listed as the object
                if (part) part->name = step->value;
                if (!part || alone) object->name = step->value;
                if (!part && alone) object->volumes.front()->name = step->value;
                const auto place = std::find(object->volumes.begin(), object->volumes.end(), part) - object->volumes.begin();
                list->GetModel()->SetName(utf(step->value), part && !alone ? list->GetModel()->GetVolumeItem(item, int(place)) : item);
            } else if (step->type == "support") {
                const bool blocks = step->value == "block";
                auto       volume = object->add_volume(support_block(*object, step->overhang, blocks, moved[object]), blocks ? ModelVolumeType::SUPPORT_BLOCKER : ModelVolumeType::SUPPORT_ENFORCER);
                volume->name      = utf(blocks ? _L("Support Blocker") : _L("Support Enforcer")) + " " + utf(number(step->overhang.from)) + " mm";
                extended.insert(object);
            } else if (step->mesh) {
                TriangleMesh mesh(*step->mesh);
                if (step->pose) mesh.transform(step->pose->inverse(), true);
                auto volume  = object->add_volume(std::move(mesh), step->region ? ModelVolumeType::PARAMETER_MODIFIER : step->hollow ? ModelVolumeType::NEGATIVE_VOLUME : ModelVolumeType::MODEL_PART);
                if (step->pose) volume->set_transformation(Geometry::Transformation(Transform3d(*step->pose * volume->get_matrix())));
                fresh[object].push_back(volume);
                volume->name = step->value;
                if (step->slot && !step->hollow) volume->config.set_key_value("extruder", new ConfigOptionInt(step->slot));
                object->invalidate_bounding_box();
                if (!step->hollow) object->ensure_on_bed(); // it can stick out below
                extended.insert(object);
                colours = true;
            } else if (step->type == "filament") {
                colours = true;
                const bool whole = !part || object->volumes.size() == 1; // the others can be removed just now
                auto &config = whole ? object->config : part->config;
                config.set_key_value("extruder", new ConfigOptionInt(step->slot));
                if (whole) // like the object list: the whole object, so also its parts
                    for (auto volume : object->volumes)
                        if (volume->is_model_part()) volume->config.erase("extruder");
            } else if (step->type == "kind") {
                part->set_type(*part_kind(step->value));
                object->invalidate_bounding_box();
                object->ensure_on_bed();
                extended.insert(object);
                colours = true;
            } else if (step->type == "align" && part) {
                const auto                       others = volumes_of(step->beside, *object);
                std::vector<const ModelVolume *> beside(others.begin(), others.end());
                if (beside.empty()) return _L("There is nothing to align this with.");
                change_part(*object, *part, Transform3d(Eigen::Translation3d(align_shift(step->value, box_of(*object, {part}), box_of(*object, beside)))));
                object->invalidate_bounding_box();
                if (part->is_model_part()) object->ensure_on_bed();
            } else if (step->type == "align") {
                BoundingBoxf3              box, beside;
                std::vector<ModelObject *> group;
                for (const auto other : objects) {
                    if (std::count(step->ids.begin(), step->ids.end(), other->id().id)) { group.push_back(other); box.merge(box_of(*other)); }
                    if (std::count(step->beside.begin(), step->beside.end(), other->id().id)) beside.merge(box_of(*other));
                }
                if (step->on_plate) {
                    auto     &plates = p->get_partplate_list();
                    const int home   = plates.find_instance_belongs(int(index_of(object)), 0);
                    beside = plates.get_plate(home >= 0 && home < plates.get_plate_count() ? home : plates.get_curr_plate_index())->get_build_volume();
                }
                if (!box.defined || !beside.defined) return _L("There is nothing to align this with.");
                const Vec3d shift = align_shift(step->value, box, beside);
                for (const auto other : group) {
                    other->instances.front()->set_offset(other->instances.front()->get_offset() + shift);
                    other->invalidate_bounding_box();
                    changed.insert(other);
                }
            } else if (step->type == "join") {
                const Transform3d back = object->instances.front()->get_matrix().inverse();
                for (const auto other : objects) {
                    if (!std::count(step->ids.begin(), step->ids.end(), other->id().id)) continue;
                    for (size_t i = 0; i < other->volumes.size(); ++i) {
                        const auto volume = other->volumes[i];
                        if (step->hollow && !volume->is_model_part()) continue;
                        auto copy = object->add_volume(*volume, step->hollow ? ModelVolumeType::NEGATIVE_VOLUME : volume->type());
                        copy->set_transformation(Geometry::Transformation(Transform3d(back * other->instances.front()->get_matrix() * volume->get_matrix())));
                        // Its place in the assembly view, and the brim ears, like ObjectList::merge().
                        copy->set_assemble_from_transform(Transform3d(object->instances.front()->get_assemble_transformation().get_matrix().inverse() * other->instances.front()->get_assemble_transformation().get_matrix() * volume->get_assemble_transformation().get_matrix()));
                        for (auto ear : other->brim_points) {
                            if (step->hollow || ear.volume_idx != int(i)) continue;
                            ear.set_transform(volume->get_matrix());
                            ear.set_transform(other->instances.front()->get_matrix());
                            ear.set_transform(back);
                            ear.volume_idx = int(object->volumes.size()) - 1;
                            object->brim_points.push_back(ear);
                        }
                        if (other->volumes.size() == 1) copy->name = other->name;
                        if (step->hollow) copy->config.reset();
                        else if (volume->is_model_part()) copy->config.set_key_value("extruder", new ConfigOptionInt(std::max(1, slot_of(*other, *volume))));
                    }
                    joined.push_back(other);
                }
                if (!step->value.empty()) {
                    object->name = step->value;
                    list->GetModel()->SetName(utf(step->value), list->GetModel()->GetItemById(int(index_of(object))));
                }
                object->invalidate_bounding_box();
                object->ensure_on_bed();
                extended.insert(object);
                colours = true;
            } else if (part) {
                const auto box  = box_of(*object, {part});
                Step       live = *step;
                if (!live.size.isZero()) live.amount = percentages(live, box.size());
                change_part(*object, *part, transform(live, anchor(live, *part, box)));
                object->invalidate_bounding_box();
                if (part->is_model_part()) object->ensure_on_bed();
            } else {
                Step live = *step;
                if (!live.size.isZero()) live.amount = percentages(live, box_of(*object).size());
                for (size_t i = 0; i < object->instances.size(); ++i) {
                    const Vec3d center = object->instance_bounding_box(i).center();
                    object->instances[i]->set_transformation(Geometry::Transformation(transform(live, center) * object->instances[i]->get_matrix()));
                }
                object->invalidate_bounding_box();
                if (step->type != "move") object->ensure_on_bed();
            }
        }
        // What became part of another object is not an object of its own anymore.
        if (!joined.empty()) {
            std::vector<ItemForDelete> gone;
            for (const auto object : joined) {
                changed.erase(object);
                extended.erase(object);
                remeshed.erase(object);
                gone.emplace_back(itObject, int(index_of(object)), -1);
            }
            std::sort(gone.begin(), gone.end(), [](const ItemForDelete &a, const ItemForDelete &b) { return a.obj_idx < b.obj_idx; });
            p->set_suppress_assemble_delete_propagation(true);
            list->delete_from_model_and_list(gone);
            p->set_suppress_assemble_delete_propagation(false);
        }
        for (auto object : remeshed) {
            object->invalidate_bounding_box();
            object->ensure_on_bed();
            Slic3r::save_object_mesh(*object);
        }
        for (auto object : extended) list->reorder_volumes_and_get_selection(int(index_of(object)));
        for (const auto *parts : {&fused, &moved_out}) {
            if (parts->empty()) continue;
            std::vector<ItemForDelete> gone;
            for (const auto &[object, volume] : *parts) gone.emplace_back(itVolume, int(index_of(object)), int(std::find(object->volumes.begin(), object->volumes.end(), volume) - object->volumes.begin()));
            std::sort(gone.begin(), gone.end(), [](const ItemForDelete &a, const ItemForDelete &b) { return std::tie(a.obj_idx, a.sub_obj_idx) < std::tie(b.obj_idx, b.sub_obj_idx); });
            // In the assembly view a part that moved to another object is still the same part.
            p->set_suppress_assemble_delete_propagation(parts == &moved_out);
            list->delete_from_model_and_list(gone);
            p->set_suppress_assemble_delete_propagation(false);
        }
        for (const auto &target : targets) // the only part is listed as the object, so that gets its new name
            if (target.step->type == "fuse" && !target.step->value.empty() && target.object->volumes.size() == 1) {
                target.object->name = target.step->value;
                list->GetModel()->SetName(utf(target.step->value), list->GetModel()->GetItemById(int(index_of(target.object))));
            }
        for (auto object : detached) {
            object->invalidate_bounding_box();
            object->ensure_on_bed();
            Slic3r::save_object_mesh(*object);
            p->model().set_assembly_pos(object);
            p->ensure_model_object_volume_assemble_initialized(object);
            list->paste_objects_into_list({index_of(object)});
        }
        for (auto object : remeshed) list->update_item_error_icon(int(index_of(object)), -1);
        for (auto object : changed) {
            const auto known = before.find(object);
            if (known == before.end()) continue;
            auto &support = known->second.support;
            for (const auto volume : object->volumes)
                if (steers_support(volume)) support.volumes.insert(volume->id().id);
            if (auto change = support_change(*object)) *change = support;
            else if (!support.values.empty() && !support.volumes.empty()) support_changes()[object->id().id].push_back(support);
        }
        if (colours) list->update_filament_values_for_items(wxGetApp().preset_bundle->filament_presets.size());
        std::vector<size_t> indices;
        for (auto object : changed) {
            indices.push_back(index_of(object));
            list->notify_instance_updated(int(indices.back()));
        }
        if (!indices.empty()) {
            p->changed_objects(indices);
            list->update_plate_values_for_items();
        }

        std::map<ModelObject *, std::vector<const Step *>> cuts;
        for (const auto &target : targets)
            if (target.step->type == "cut") cuts[target.object].push_back(target.step);
        for (const auto &[object, own] : cuts) {
            std::set<size_t> others;
            for (const auto other : objects) others.insert(other->id().id);
            const SupportChange support = before[object].support;
            const wxString      failure = cut_object(p, index_of(object), own);
            if (!failure.empty()) return failure;
            if (support.values.empty()) continue;
            for (const auto piece : objects)
                if (!others.count(piece->id().id)) inherit_support_change(support, *piece);
        }

        // With the functions of the object list, which work on what is selected there.
        for (const auto &target : targets) {
            const bool merge = target.step->type == "merge";
            if (!merge && target.step->type != "split") continue;
            const size_t                count = objects.size(), parts = merge ? 0 : target.object->volumes.size();
            std::vector<ObjectVolumeID> selected;
            for (const auto object : objects)
                if (merge ? std::find(target.step->ids.begin(), target.step->ids.end(), object->id().id) != target.step->ids.end() : object == target.object) selected.push_back({object, nullptr});
            const wxString name = merge ? wxString() : clean(target.object->name);
            list->select_items(selected);
            if (merge) list->merge(true);
            else if (target.step->value == "parts") list->split(true);
            else p->split_object(target.object, true);
            const bool done = merge ? objects.size() == count - selected.size() + 1 : target.step->value == "parts" ? target.object->volumes.size() > parts : objects.size() > count;
            if (done && merge && !target.step->value.empty()) {
                objects.back()->name = target.step->value;
                list->GetModel()->SetName(utf(target.step->value), list->GetModel()->GetItemById(int(objects.size()) - 1));
            }
            if (!done) return merge ? _L("The objects could not be merged.") : wxString::Format(_L("%s could not be split."), name);
        }

        auto &plates   = p->get_partplate_list();
        int   shown    = -1;
        auto  to_plate = [&](ModelObject *object, ModelObject *origin, int plate) {
            const int index = int(index_of(object)), source = int(index_of(origin));
            for (size_t i = 0; i < object->instances.size(); ++i) {
                // The same place on the other plate, or its center when the object was on none.
                const int from  = plates.find_instance_belongs(source, int(i));
                Vec3d     shift = from >= 0 && from < plates.get_plate_count() ? Vec3d(plates.get_plate(plate)->get_origin() - plates.get_plate(from)->get_origin()) :
                                                                              Vec3d(plates.get_plate(plate)->get_build_volume().center() - object->instance_bounding_box(i).center());
                shift.z() = 0;
                object->instances[i]->set_offset(object->instances[i]->get_offset() + shift);
            }
            object->invalidate_bounding_box();
            list->notify_instance_updated(index);
            p->changed_objects({size_t(index)});
        };
        const int opened = plates.get_curr_plate_index();
        for (const auto &target : targets) {
            if (target.step->type != "copy") continue;
            const size_t first = objects.size();
            // Copies land on the current plate.
            const int home = plates.find_instance_belongs(int(index_of(target.object)), 0);
            if (home >= 0 && home < plates.get_plate_count() && home != plates.get_curr_plate_index()) plates.select_plate(home);
            auto &selection = p->get_view3D_canvas3D()->get_selection();
            selection.clear();
            selection.add_object(unsigned(index_of(target.object)));
            selection.clone(int(target.step->amount.x()));
            if (const auto known = before.find(target.object); known != before.end() && !known->second.support.values.empty())
                for (size_t i = first; i < objects.size(); ++i) inherit_support_change(known->second.support, *objects[i]);
            for (size_t i = first; i < objects.size() && !target.step->slot; ++i) { // Bambu Studio puts all bodies of a copy at the same place
                const auto &from = target.object->instances;
                const auto &to   = objects[i]->instances;
                if (to.size() < 2 || to.size() != from.size()) continue;
                for (size_t k = 1; k < to.size(); ++k) to[k]->set_offset(to[0]->get_offset() + from[k]->get_offset() - from[0]->get_offset());
                objects[i]->invalidate_bounding_box();
                list->notify_instance_updated(int(i));
                p->changed_objects({i});
            }
            if (!target.step->slot) continue;
            // Each copy goes to the place of the original, on a plate of its own.
            const int plates_needed = target.step->slot - 1 + int(objects.size() - first);
            while (plates.get_plate_count() < plates_needed) plates.add_plate();
            for (size_t i = first; i < objects.size(); ++i) {
                for (size_t k = 0; k < std::min(objects[i]->instances.size(), target.object->instances.size()); ++k)
                    objects[i]->instances[k]->set_offset(target.object->instances[k]->get_offset());
                to_plate(objects[i], target.object, target.step->slot - 1 + int(i - first));
            }
            shown = plates_needed - 1;
        }

        for (const auto &target : targets) {
            if (target.step->type != "plate") continue;
            shown = target.step->slot - 1;
            while (shown >= plates.get_plate_count()) plates.add_plate(); // can move all others, so before looking at positions
            if (target.object) to_plate(target.object, target.object, shown);
        }
        if (shown < 0 && plates.get_curr_plate_index() != opened) shown = opened;
        if (shown >= 0) {
            list->reload_all_plates();
            p->select_plate(shown);
        }
        // On the plate that is open now.
        for (const auto &target : targets) {
            if (target.object || (!target.step->mesh && !target.step->drawing)) continue;
            if (redrawn.count(target.step)) continue;
            if (target.step->drawing ? !add_drawing(p, *target.step, nullptr) : !add_shape(p, *target.step)) return _L("There is no room for this on the plate.");
            list->update_filament_values_for_items(wxGetApp().preset_bundle->filament_presets.size());
        }
        p->update();
        return {};
    }

    // Settings, profiles and layer changes are not part of the undo history of Bambu Studio, so keep what changed.
    struct SettingsChange
    {
        std::string              process_before, process;
        DynamicPrintConfig       before, after;  // only what changed, including what Bambu Studio changed along
        DynamicPrintConfig       edits, full;    // what the user had changed in the earlier profile, and all settings after the change
        std::vector<std::string> filaments_before, filaments;
        std::map<size_t, std::pair<FilamentColour, FilamentColour>> colours; // per filament: before and after
        std::vector<double>      flush_before, flush;
        std::string              bed_before, bed;
        InfoTexts                info_before, info;
        int                      bed_plate = -1; // with a type of its own, -1: that of the project
        std::string              filament_open, filament; // the filament profile that was open for editing, and the one with other settings
        DynamicPrintConfig       filament_before, filament_after;
        wxString                 skipped;        // what could not be done after all
        int                      plate = -1;     // with other layer changes
        CustomGCode::Info        layers_before, layers;

        bool empty() const
        {
            return process == process_before && before.empty() && filaments == filaments_before && colours.empty() && bed == bed_before && info == info_before && filament_before.empty() && plate < 0;
        }
    };

    // Settings that the settings page changes along with others, see Tab::on_value_change(). A setting that is part of
    // the order itself stays as asked.
    // Without a value of its own, and without what add_linked() set along with it.
    static void drop_setting(ModelConfig &config, const std::string &key)
    {
        if (const auto density = config.get().option<ConfigOptionPercent>("sparse_infill_density"); density && key == "sparse_infill_density") {
            const double value = density->value;
            for (const char *linked : {"skin_infill_density", "skeleton_infill_density"})
                if (const auto own = config.get().option<ConfigOptionPercent>(linked); own && own->value == value) config.erase(linked);
        }
        if (const auto width = config.get().option<ConfigOptionFloat>("sparse_infill_line_width"); width && key == "sparse_infill_line_width") {
            const double value = width->value;
            for (const char *linked : {"skin_infill_line_width", "skeleton_infill_line_width"})
                if (const auto own = config.get().option<ConfigOptionFloat>(linked); own && own->value == value) config.erase(linked);
        }
        if (key == "enable_support" && config.has(key) && config.get().opt_bool(key) && config.has("detect_overhang_wall") && config.get().opt_bool("detect_overhang_wall")) config.erase("detect_overhang_wall");
        config.erase(key);
    }

    static void add_linked(DynamicPrintConfig &settings, const std::set<std::string> &asked)
    {
        if (const auto density = settings.option<ConfigOptionPercent>("sparse_infill_density"))
            for (const char *key : {"skin_infill_density", "skeleton_infill_density"})
                if (!asked.count(key)) settings.set_key_value(key, new ConfigOptionPercent(density->value));
        if (const auto width = settings.option<ConfigOptionFloat>("sparse_infill_line_width"))
            for (const char *key : {"skin_infill_line_width", "skeleton_infill_line_width"})
                if (!asked.count(key)) settings.set_key_value(key, new ConfigOptionFloat(width->value));
        if (settings.has("enable_support") && settings.opt_bool("enable_support") && !asked.count("detect_overhang_wall")) settings.set_key_value("detect_overhang_wall", new ConfigOptionBool(true));
    }

    static void load_settings(const DynamicPrintConfig &settings)
    {
        if (auto tab = wxGetApp().get_tab(Preset::TYPE_PRINT)) tab->load_config(settings);
    }

    // Like choosing the profile in the sidebar.
    static void set_filament_profile(Plater *p, size_t index, const std::string &name)
    {
        auto             bundle = wxGetApp().preset_bundle;
        const std::string old   = bundle->filament_presets[index];
        if (p->sidebar().is_multifilament()) {
            bundle->set_filament_preset(index, name);
            if (!p->on_filament_change(index)) return bundle->set_filament_preset(index, old);
            p->sidebar().update_presets(Preset::TYPE_FILAMENT);
        } else
            wxGetApp().get_tab(Preset::TYPE_FILAMENT)->select_preset(name);
        p->on_config_change(bundle->full_config());
        p->update_project_dirty_from_presets();
        bundle->export_selections(*wxGetApp().app_config);
        if (wxGetApp().app_config->get("auto_calculate_flush") == "all") p->sidebar().auto_calc_flushing_volumes(int(index));
        for (auto plate : p->get_partplate_list().get_plate_list()) plate->update_slice_result_valid_state(false);
    }

    // Like choosing a colour in the sidebar.
    static void set_filament_colour(Plater *p, size_t index, const FilamentColour &colour)
    {
        auto              &bundle = *wxGetApp().preset_bundle;
        DynamicPrintConfig config = bundle.project_config;
        for (size_t i = 0; i < colour.size(); ++i) {
            auto &values = config.option<ConfigOptionStrings>(colour_keys()[i], true)->values;
            if (values.size() <= index) values.resize(index + 1);
            values[index] = colour[i];
        }
        bundle.project_config.apply(config);
        p->update_project_dirty_from_presets();
        bundle.export_selections(*wxGetApp().app_config);
        p->sidebar().update_presets(Preset::TYPE_FILAMENT);
        p->on_config_change(config);
        // At once, because slicing can be the next step: how much is flushed depends on the colours.
        wxCommandEvent event(EVT_FILAMENT_COLOR_CHANGED);
        event.SetInt(int(index));
        p->GetEventHandler()->ProcessEvent(event);
        for (auto plate : p->get_partplate_list().get_plate_list()) plate->update_slice_result_valid_state(false);
    }

    // How much is flushed from each filament to each other one. Bambu Studio calculates it again when a colour or a
    // profile changes, and the user can have changed it.
    static std::vector<double> flush_volumes()
    {
        const auto option = wxGetApp().preset_bundle->project_config.option<ConfigOptionFloats>("flush_volumes_matrix");
        return option ? option->values : std::vector<double>();
    }
    static void set_flush_volumes(Plater *p, const std::vector<double> &volumes)
    {
        wxGetApp().preset_bundle->project_config.option<ConfigOptionFloats>("flush_volumes_matrix", true)->values = volumes;
        // As the window for these volumes does it.
        p->sidebar().set_flushing_volume_warning(is_flush_config_modified());
        wxGetApp().preset_bundle->export_selections(*wxGetApp().app_config);
        p->update_project_dirty_from_presets();
        p->update();
        for (auto plate : p->get_partplate_list().get_plate_list()) plate->update_slice_result_valid_state(false);
    }

    // Shows this profile in the filament settings, as clicking the edit button of a filament does. No slot gets
    // another profile by that.
    static bool open_filament(Plater *p, const std::string &name)
    {
        const auto &filaments = wxGetApp().preset_bundle->filaments;
        if (filaments.get_edited_preset().name == name) return true;
        if (filaments.current_is_dirty()) return false;
        p->sidebar().finish_param_edit();
        if (auto tab = wxGetApp().get_tab(Preset::TYPE_FILAMENT)) tab->select_preset(name);
        return filaments.get_edited_preset().name == name;
    }
    static void load_filament_settings(Plater *p, const DynamicPrintConfig &settings)
    {
        if (auto tab = wxGetApp().get_tab(Preset::TYPE_FILAMENT)) tab->load_config(settings);
        p->on_config_change(wxGetApp().preset_bundle->full_config());
        p->update_project_dirty_from_presets();
        for (auto plate : p->get_partplate_list().get_plate_list()) plate->update_slice_result_valid_state(false);
    }

    static bool set_bed_type(Plater *p, int index, const std::string &name)
    {
        if (index < 0) return p->sidebar().set_bed_type(name);
        const auto &keys  = print_config_def.get("curr_bed_type")->enum_values;
        const auto  found = std::find(keys.begin(), keys.end(), name);
        const auto  plate = p->get_partplate_list().get_plate(index);
        if (!plate || found == keys.end()) return false;
        plate->set_bed_type(BedType(found - keys.begin() + 1));
        p->update_project_dirty_from_presets();
        p->set_plater_dirty(true);
        p->update();
        return true;
    }

    static SettingsChange change_settings(Plater *p, const std::vector<Step> &steps)
    {
        SettingsChange change;
        auto          &bundle = *wxGetApp().preset_bundle;
        change.process_before = change.process = bundle.prints.get_edited_preset().name;
        change.filaments_before = change.filaments = bundle.filament_presets;
        if (std::none_of(steps.begin(), steps.end(), [](const Step &step) { return step.changes_settings(); })) return change;
        for (const auto &step : steps) {
            if (step.type != "profile" || step.slot) continue;
            const auto &saved = bundle.prints.get_selected_preset().config;
            for (const auto &key : saved.diff(print_config())) change.edits.set_key_value(key, print_config().option(key)->clone());
            wxGetApp().get_tab(Preset::TYPE_PRINT)->select_preset(step.value); // asks what to do with changed settings
            p->on_config_change(bundle.full_config());
            change.process = bundle.prints.get_edited_preset().name;
        }

        const DynamicPrintConfig before = print_config();
        DynamicPrintConfig       wanted;
        for (const auto &step : steps) {
            if (step.type != "set" || step.object >= 0 || step.slot) continue;
            std::unique_ptr<ConfigOption> option(before.option(step.setting)->clone());
            option->deserialize(step.value);
            wanted.set_key_value(step.setting, option.release());
        }
        if (!wanted.empty()) {
            const auto keys = wanted.keys();
            add_linked(wanted, std::set<std::string>(keys.begin(), keys.end()));
            load_settings(wanted); // Bambu Studio can ask a question or adapt related settings here
            // Some printers need the tower, so the settings page has questions about this one.
            if (wanted.has("enable_prime_tower") && *wanted.option("enable_prime_tower") != *before.option("enable_prime_tower"))
                wxGetApp().get_tab(Preset::TYPE_PRINT)->on_value_change("enable_prime_tower", boost::any(wanted.opt_bool("enable_prime_tower")));
        }
        for (const auto &key : before.diff(print_config())) {
            change.before.set_key_value(key, before.option(key)->clone());
            change.after.set_key_value(key, print_config().option(key)->clone());
        }
        change.full = print_config();

        change.flush_before = flush_volumes();
        for (const auto &step : steps)
            if (step.type == "profile" && step.slot && size_t(step.slot) <= bundle.filament_presets.size()) set_filament_profile(p, step.slot - 1, step.value);
        change.filaments = bundle.filament_presets;
        for (const auto &step : steps) {
            if (step.type != "color" || size_t(step.slot) > bundle.filament_presets.size()) continue;
            const FilamentColour old = filament_colour(step.slot - 1);
            set_filament_colour(p, step.slot - 1, plain_colour(step.value));
            change.colours[step.slot - 1] = {old, filament_colour(step.slot - 1)};
        }
        change.flush = flush_volumes();

        DynamicPrintConfig values;
        for (const auto &step : steps) {
            const auto profile = step.type == "set" && step.slot ? filament_profile(step.slot) : nullptr;
            if (!profile) continue;
            change.filament = profile->name;
            std::unique_ptr<ConfigOption> option(profile->config.option(step.setting)->clone());
            option->deserialize(step.value);
            values.set_key_value(step.setting, option.release());
        }
        if (!values.empty()) {
            change.filament_open = bundle.filaments.get_edited_preset().name;
            if (open_filament(p, change.filament)) {
                const DynamicPrintConfig old = bundle.filaments.get_edited_preset().config;
                load_filament_settings(p, values);
                const auto &now = bundle.filaments.get_edited_preset().config;
                for (const auto &key : old.diff(now)) {
                    change.filament_before.set_key_value(key, old.option(key)->clone());
                    change.filament_after.set_key_value(key, now.option(key)->clone());
                }
            }
        }

        change.info_before = change.info = info_texts(p);
        for (const auto &step : steps)
            for (size_t i = 0; i < change.info.size(); ++i)
                if (step.type == "info" && step.setting == info_keys()[i]) change.info[i] = step.value;
        if (change.info != change.info_before) set_info_texts(p, change.info);

        // The plate that the order is about, which does not have to be the one that is open after it.
        const auto bed    = std::find_if(steps.rbegin(), steps.rend(), [](const Step &step) { return step.type == "bed"; });
        auto      &plates = p->get_partplate_list();
        const int  about  = bed != steps.rend() && bed->slot > 0 && bed->slot <= plates.get_plate_count() ? bed->slot - 1 : plates.get_curr_plate_index();
        change.bed_before = change.bed = bed_type(p, about);
        if (const auto plate = plates.get_plate(about); plate && plate->get_bed_type() != btDefault) change.bed_plate = about;
        if (bed != steps.rend() && set_bed_type(p, change.bed_plate, bed->value)) change.bed = bed_type(p, about);

        if (std::any_of(steps.begin(), steps.end(), [](const Step &step) { return step.changes_layers(); })) {
            change.plate         = sync_plate(p);
            change.layers_before = layer_changes(p);
            change.layers        = change.layers_before;
            auto      &items     = change.layers.gcodes;
            const auto colors    = p->get_extruder_colors_from_plater_config();
            for (const auto &step : steps) {
                if (!step.changes_layers()) continue;
                const auto   kind = step.type == "pause" ? CustomGCode::PausePrint : CustomGCode::ToolChange;
                const double z    = step.amount.z();
                const bool   gone = step.value == "remove";
                // The user can have left out the step that takes away the other one.
                if (!gone && std::any_of(items.begin(), items.end(), [&](const CustomGCode::Item &item) { return item.type != kind && std::abs(item.print_z - z) < 0.01; })) {
                    change.skipped += " " + wxString::Format(_L("%s was not added: that layer already has something else."), step.title);
                    continue;
                }
                items.erase(std::remove_if(items.begin(), items.end(), [&](const CustomGCode::Item &item) { return item.type == kind && (z == 0 || std::abs(item.print_z - z) < 0.01); }), items.end());
                if (!gone) items.push_back({z, kind, std::max(step.slot, 1), step.slot && size_t(step.slot) <= colors.size() ? colors[step.slot - 1] : std::string(), std::string()});
            }
            std::sort(items.begin(), items.end());
            change.layers.mode = bundle.filament_presets.size() > 1 ? CustomGCode::MultiAsSingle : CustomGCode::SingleExtruder; // like the layer slider
            set_layer_changes(p, change.plate, change.layers);
        }
        return change;
    }

    // Puts back what still has the value the assistant gave it. Returns whether that was everything.
    static bool restore_settings(Plater *p, const SettingsChange &change)
    {
        auto &bundle   = *wxGetApp().preset_bundle;
        bool  complete = true;
        const bool flush_back = change.flush != change.flush_before && flush_volumes() == change.flush; // not if the user changed it since then
        const std::string process = bundle.prints.get_edited_preset().name;
        // Before the profiles, because these are changes of a profile.
        if (!change.filament_before.empty()) {
            const auto &edited = bundle.filaments.get_edited_preset();
            if (edited.name == change.filament) {
                DynamicPrintConfig back;
                for (const auto &key : change.filament_before.keys())
                    if (*edited.config.option(key) == *change.filament_after.option(key)) back.set_key_value(key, change.filament_before.option(key)->clone());
                load_filament_settings(p, back);
                for (const auto &key : change.filament_before.keys())
                    if (*edited.config.option(key) != *change.filament_before.option(key)) complete = false;
            } else
                complete = false;
        }
        if (!change.filament_open.empty() && bundle.filaments.find_preset(change.filament_open)) open_filament(p, change.filament_open);
        if (change.process != change.process_before) {
            if (process == change.process && print_config().diff(change.full).empty()) {
                bundle.prints.discard_current_changes(); // these came from the assistant or are in edits
                wxGetApp().get_tab(Preset::TYPE_PRINT)->select_preset(change.process_before, false, "", true, true);
                if (!change.edits.empty()) load_settings(change.edits);
                p->on_config_change(bundle.full_config());
                complete &= bundle.prints.get_edited_preset().name == change.process_before;
            } else
                complete = false;
        } else if (!change.before.empty()) {
            if (process == change.process) {
                DynamicPrintConfig back;
                for (const auto &key : change.before.keys())
                    if (*print_config().option(key) == *change.after.option(key)) back.set_key_value(key, change.before.option(key)->clone());
                load_settings(back);
                for (const auto &key : change.before.keys())
                    if (*print_config().option(key) != *change.before.option(key)) complete = false;
            } else
                complete = false;
        }
        if (change.filaments.size() == bundle.filament_presets.size() && change.filaments_before.size() == change.filaments.size()) {
            for (size_t i = 0; i < change.filaments.size(); ++i) {
                if (change.filaments[i] == change.filaments_before[i]) continue;
                if (bundle.filament_presets[i] == change.filaments[i]) set_filament_profile(p, i, change.filaments_before[i]);
                if (bundle.filament_presets[i] != change.filaments_before[i]) complete = false;
            }
        } else if (change.filaments != change.filaments_before)
            complete = false;
        for (const auto &[index, colour] : change.colours) { // after the profiles, because those can bring a colour
            if (change.filaments.size() == bundle.filament_presets.size() && filament_colour(index) == colour.second) set_filament_colour(p, index, colour.first);
            if (filament_colour(index) != colour.first) complete = false;
        }
        if (flush_back && flush_volumes() != change.flush_before) set_flush_volumes(p, change.flush_before); // after the filaments, because those calculate it again
        if (change.bed != change.bed_before) {
            const bool own = change.bed_plate >= 0;
            auto now = [&] { return own ? bed_type(p, change.bed_plate) : bed_key(wxGetApp().preset_bundle->project_config.opt_enum<BedType>("curr_bed_type")); };
            if (now() == change.bed) set_bed_type(p, change.bed_plate, change.bed_before);
            if (now() != change.bed_before) complete = false;
        }
        if (change.info != change.info_before) {
            auto texts = info_texts(p);
            for (size_t i = 0; i < texts.size(); ++i) {
                if (change.info[i] == change.info_before[i]) continue;
                if (texts[i] == change.info[i] && !writes_info()) texts[i] = change.info_before[i];
                else complete = false;
            }
            if (texts != info_texts(p)) set_info_texts(p, texts);
        }
        if (change.plate >= 0) {
            const auto now = p->model().plates_custom_gcodes.find(change.plate);
            if (now != p->model().plates_custom_gcodes.end() && now->second == change.layers) set_layer_changes(p, change.plate, change.layers_before);
            else complete = false;
        }
        return complete;
    }

    // What came out differently than proposed.
    static wxString differences(const std::vector<Step> &steps, const SettingsChange &change)
    {
        wxString text = change.skipped;
        std::set<std::string> asked;
        for (const auto &step : steps) {
            if (step.type == "profile") {
                const std::string now = step.slot ? change.filaments[step.slot - 1] : change.process;
                if (now != step.value) text += " " + wxString::Format(_L("Bambu Studio kept %s."), clean(now));
            }
            if (step.type != "set" || step.object >= 0) continue;
            if (!step.slot) asked.insert(step.setting);
            const auto        profile = step.slot ? filament_profile(step.slot) : nullptr;
            const std::string now     = profile ? profile->config.opt_serialize(step.setting) : print_config().opt_serialize(step.setting);
            if (now != step.value) text += " " + wxString::Format(_L("Bambu Studio set %s to %s."), setting_name(step.setting), shown_value(step.setting, now));
        }
        wxString along;
        for (const auto &key : change.after.keys())
            if (!asked.count(key)) along += (along.empty() ? "" : ", ") + setting_name(key) + " (" + shown_value(key, change.after.opt_serialize(key)) + ")";
        if (!along.empty()) text += " " + wxString::Format(_L("Also changed by Bambu Studio: %s."), along);
        return text;
    }

    // ---- Slicing ------------------------------------------------------------------------------
    // Time and filament of the current plate, null without a valid result.
    static Json slice_stats(Plater *p)
    {
        auto plate = p->get_partplate_list().get_curr_plate();
        if (!plate || p->is_background_process_slicing() || !plate->is_slice_result_valid() || !plate->get_slice_result()) return nullptr;
        const auto &result = *plate->get_slice_result();
        const auto &stats  = result.print_statistics;
        auto   sum   = [](const auto &values) { double total = 0; for (const auto &v : values) total += v.second; return total; };
        double grams = 0;
        for (const auto &[slot, volume] : stats.total_volumes_per_extruder)
            if (slot < result.filament_densities.size()) grams += volume * result.filament_densities[slot] * 0.001;
        // As the preview shows it: from the price in the filament profile, without a currency.
        const double cost = plate->fff_print() ? plate->fff_print()->print_statistics().total_cost : 0;
        return {{"seconds", std::round(stats.modes[0].time)}, {"cost", std::isfinite(cost) ? rounded(cost) : 0.}, {"grams", std::isfinite(grams) ? std::round(grams * 100) / 100 : 0.}, {"filament_changes", stats.total_filament_changes},
                {"tower_mm3", sum(stats.wipe_tower_volumes_per_extruder)}, {"flush_mm3", sum(stats.flush_per_filament)}, {"total_mm3", sum(stats.total_volumes_per_extruder)}};
    }
    // What Bambu Studio itself warns about in the slice result.
    static std::vector<std::string> slice_warnings(Plater *p)
    {
        std::vector<std::string> warnings;
        auto plate = p->get_partplate_list().get_curr_plate();
        if (!plate || p->is_background_process_slicing() || !plate->is_slice_result_valid() || !plate->fff_print()) return warnings;
        auto add = [&warnings](wxString text) {
            text.Replace("\n", " ");
            const std::string line = utf(clean(utf(text), 300));
            // Without a space it is an internal code.
            if (line.find(' ') != std::string::npos && warnings.size() < 6 && std::find(warnings.begin(), warnings.end(), line) == warnings.end()) warnings.push_back(line);
        };
        const Print *print = plate->fff_print();
        for (int step = 0; step < int(psCount); ++step)
            for (const auto &warning : print->step_state_with_warnings(PrintStep(step)).warnings)
                if (warning.current) add(utf(warning.message));
        for (const PrintObject *object : print->objects())
            for (int step = 0; step < int(posCount); ++step)
                for (const auto &warning : object->step_state_with_warnings(PrintObjectStep(step)).warnings)
                    if (warning.current) add(utf(warning.message));
        if (plate->get_slice_result() && plate->get_slice_result()->conflict_result) {
            const auto &conflict = *plate->get_slice_result()->conflict_result;
            auto name = [](const std::string &object) { return object == "WipeTower" ? _L("the prime tower") : clean(object); };
            add(wxString::Format(_L("Print paths conflict at a height of %.2f mm: %s and %s. Move them further apart."), conflict._height, name(conflict._objName1), name(conflict._objName2)));
        }
        if (plate->get_slice_result())
            for (auto warning : plate->get_slice_result()->warnings) add(p->get_slice_warning_string(warning));
        return warnings;
    }
    static wxString time_text(const Json &stats)
    {
        const int minutes = int(std::lround(stats["seconds"].get<double>() / 60));
        if (minutes < 60) return wxString::Format(_L("%d min"), minutes);
        return minutes % 60 ? wxString::Format(_L("%d h %d min"), minutes / 60, minutes % 60) : wxString::Format(_L("%d h"), minutes / 60);
    }
    static wxString stats_text(const Json &stats) { return stats["grams"] > 0 ? wxString::Format(_L("%s, %s g of filament"), time_text(stats), number(stats["grams"])) : time_text(stats); }
};

}} // namespace Slic3r::GUI
