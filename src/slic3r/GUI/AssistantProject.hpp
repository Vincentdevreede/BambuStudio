#pragma once
// What the assistant (AssistantPanel.hpp) knows about the project and what it can do with it. Everything a
// provider proposes is checked here against the live project, and carried out with the operations that
// Bambu Studio has itself. No provider code here. Included only through AssistantPanel.hpp.
#include "AssistantProvider.hpp"
#include "GUI_Factories.hpp"
#include "GUI_ObjectList.hpp"
#include "PartPlate.hpp"
#include "Selection.hpp"
#include "Tab.hpp"
#include "slic3r/Utils/UndoRedo.hpp"
#include "libslic3r/GCode/GCodeProcessor.hpp"
#include "libslic3r/LocalesUtils.hpp"
#include "libslic3r/PrintConfig.hpp"
#include <map>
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
    static wxString clean(const std::string &name)
    {
        wxString text;
        for (wxUniChar c : utf(name)) {
            const auto code = c.GetValue();
            const bool hidden = code < 0x20 || (code >= 0x7F && code < 0xA0) || code == 0x061C || (code >= 0x200B && code <= 0x200F) ||
                                (code >= 0x2028 && code <= 0x202E) || (code >= 0x2060 && code <= 0x206F) || code == 0xFEFF;
            text += hidden ? wxUniChar('?') : c;
        }
        return text.length() > 60 ? text.Left(60) + "..." : text;
    }
    static wxString parts_text(int count) { return wxString::Format(count == 1 ? "%d onderdeel" : "%d onderdelen", count); }

    // ---- Project data -------------------------------------------------------------------------
    static double rounded(double value) { return std::round(value * 100) / 100; }

    static Json capture(Plater *p)
    {
        std::set<std::pair<int, int>> selected;
        const auto &selection = p->get_selection();
        for (auto k : selection.get_volume_idxs())
            if (auto v = selection.get_volume(k)) selected.emplace(v->object_idx(), v->volume_idx());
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
            if (const Json stats = slice_stats(p); !stats.is_null()) state["slice"] = stats;
        }
        state["settings"]  = capture_settings();
        state["filaments"] = capture_filaments(p);
        state["objects"] = capture_objects(p);
        for (auto &object : state["objects"])
            for (auto &part : object["parts"])
                part["selected"] = selected.count({object["index"].get<int>(), part["index"].get<int>()}) != 0;
        return state;
    }

    // Name and colour of each filament. Parts refer to these by slot.
    static Json capture_filaments(Plater *p)
    {
        Json       filaments = Json::array();
        const auto bundle    = wxGetApp().preset_bundle;
        const auto colors    = p->get_extruder_colors_from_plater_config();
        for (size_t i = 0; bundle && i < bundle->filament_presets.size(); ++i)
            filaments.push_back({{"slot", i + 1}, {"name", bundle->filament_presets[i]}, {"color", i < colors.size() ? colors[i] : std::string()}});
        return filaments;
    }

    // Everything a change followed by an undo has to bring back.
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
                const int  slot = v->config.has("extruder") ? v->config.opt_int("extruder") : object->config.has("extruder") ? object->config.opt_int("extruder") : 0;
                const auto used = v->get_extruders(GlobalFeatureFilaments{}); // includes painted colours
                row["parts"].push_back({{"index", j++}, {"id", v->id().id}, {"name", v->name}, {"solid", v->is_model_part()},
                                        {"size_mm", rounded3(box.size())}, {"offset", {offset.x(), offset.y(), offset.z()}}, {"slot", slot}, {"slots", std::set<int>(used.begin(), used.end())}});
            }
            if (total.defined) {
                row["size_mm"]     = rounded3(total.size());
                row["position_mm"] = {rounded(total.center().x()), rounded(total.center().y())};
            }
            row["plate"] = object->instances.empty() ? 0 : p->get_partplate_list().find_instance_belongs(i - 1, 0) + 1;
            for (const auto &key : setting_keys())
                if (object->config.has(key)) row["settings"][key] = short_value(object->config.opt_serialize(key));
            objects.push_back(row);
        }
        return objects;
    }

    static std::vector<ObjectLook> look(Plater *p)
    {
        std::vector<ObjectLook> objects;
        const Json state = capture_objects(p);
        for (size_t i = 0; i < p->model().objects.size(); ++i) {
            const auto object = p->model().objects[i];
            objects.push_back({object->id().id, {}});
            for (size_t j = 0; j < object->volumes.size(); ++j) {
                const auto  v     = object->volumes[j];
                const Vec3d local = v->get_matrix() * v->mesh().bounding_box().center();
                objects.back().second.push_back({v->name, v->is_model_part(), state[i]["parts"][j]["slot"].get<int>(), v->mesh().facets_count(), v->mmu_segmentation_facets.get_data().second,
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
        if (!p || p->is_loading_project() || p->is_background_process_slicing() || p->is_any_job_running() || p->is_assemble_undo_stack_active()) return false;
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

    static DynamicPrintConfig &print_config() { return wxGetApp().preset_bundle->prints.get_edited_preset().config; }
    static ConfigOptionType    base_type(const ConfigOptionDef &def) { return ConfigOptionType(def.type & ~coVectorType); }

    static bool per_object(const std::string &key)
    {
        static const std::vector<std::string> keys = SettingsFactory::get_options(false);
        return key != "spiral_mode" && std::find(keys.begin(), keys.end(), key) != keys.end();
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

    // As the settings page shows it, for example "30%", "Gyroid" or "aan".
    static wxString shown_value(const std::string &key, const std::string &stored)
    {
        const auto       *def   = print_config_def.get(key);
        const std::string value = short_value(stored);
        if (!def) return utf(value);
        if (base_type(*def) == coBool && (value == "0" || value == "1")) return value == "1" ? "aan" : "uit";
        const auto option = std::find(def->enum_values.begin(), def->enum_values.end(), value);
        if (base_type(*def) == coEnum && option != def->enum_values.end() && def->enum_labels.size() == def->enum_values.size())
            return _L(def->enum_labels[option - def->enum_values.begin()]);
        const std::string unit = def->sidetext.substr(0, def->sidetext.find(" or "));
        return comma(utf(value)) + (unit.empty() || unit == "%" || value.back() == '%' ? wxString() : " " + _L(unit));
    }
    static wxString setting_name(const std::string &key)
    {
        const auto *def = print_config_def.get(key);
        return def ? _L(def->label) : utf(key);
    }

    static Json capture_settings()
    {
        Json        settings = Json::object();
        const auto &config   = print_config();
        for (const auto &key : setting_keys()) {
            const auto *def = print_config_def.get(key);
            if (!def || !config.has(key)) continue;
            Json row = {{"name", utf(setting_name(key))}, {"value", short_value(config.opt_serialize(key))}};
            if (base_type(*def) == coEnum) row["options"] = def->enum_values;
            else if (base_type(*def) != coBool) {
                if (def->min > ConfigOptionDef::min_default) row["min"] = def->min;
                if (def->max < ConfigOptionDef::max_default) row["max"] = def->max;
                if (!def->sidetext.empty()) row["unit"] = def->sidetext;
            }
            if (per_object(key)) row["per_object"] = true;
            settings[key] = row;
        }
        return settings;
    }

    // Turns the text of a provider into a valid value of this setting. Returns why not.
    static wxString read_setting(const std::string &key, const std::string &text, std::unique_ptr<ConfigOption> &option)
    {
        const auto         *def     = print_config_def.get(key);
        const ConfigOption *current = print_config().option(key);
        if (!def || !current || std::find(setting_keys().begin(), setting_keys().end(), key) == setting_keys().end())
            return "De assistent kan de instelling " + clean(key) + " niet wijzigen.";
        const wxString refusal = clean(text) + " is geen geldige waarde voor " + setting_name(key) + ".";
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
        int              object = -1, part = -1, slot = 0;
        std::vector<int> objects;              // to orient, empty: all
        std::vector<size_t> ids;               // of these objects, because removing shifts every index
        Vec3d            amount = Vec3d::Zero();
        wxString         title, detail;
        Json             filaments = Json::array();
        bool runs_later() const { return type == "orient" || type == "arrange" || type == "slice"; }
        bool changes_model() const { return type != "slice" && (type != "set" || object >= 0); }
    };

    static Transform3d around(const Vec3d &center, const Transform3d &change)
    {
        return Eigen::Translation3d(center) * change * Eigen::Translation3d(-center) * Transform3d::Identity();
    }
    static Transform3d transform(const Step &step, const Vec3d &center)
    {
        if (step.type == "move") return Transform3d(Eigen::Translation3d(step.amount));
        if (step.type == "scale") return around(center, Transform3d(Eigen::Scaling(Vec3d(step.amount / 100.))));
        const Vec3d turn = step.amount * PI / 180.;
        return around(center, Transform3d(Eigen::AngleAxisd(turn.z(), Vec3d::UnitZ()) * Eigen::AngleAxisd(turn.y(), Vec3d::UnitY()) * Eigen::AngleAxisd(turn.x(), Vec3d::UnitX())));
    }
    // For the user, so with a decimal comma.
    static wxString comma(wxString text) { text.Replace(".", ","); return text; }
    static wxString number(double value) { return comma(utf(float_to_string_decimal_point(std::round(value * 10) / 10))); }

    // Turns proposed actions into steps, built from the live project and never from the text of a
    // provider. Returns why the proposal is refused.
    static wxString plan(Plater *p, const Json &actions, std::vector<Step> &steps)
    {
        const auto                  &objects   = p->model().objects;
        const Json                   state     = capture_objects(p), filaments = capture_filaments(p);
        std::map<int, std::set<int>> removed; // object -> parts, no parts: the whole object
        auto object_name = [&](int index) { return clean(objects[index]->name); };

        for (const auto &action : actions) {
            const std::string type   = action["type"];
            const auto        chosen = action["objects"].get<std::vector<int>>(), parts = action["parts"].get<std::vector<int>>();
            const Vec3d       amount(action["x"], action["y"], action["z"]);
            for (int index : chosen)
                if (size_t(index) >= objects.size()) return "Een object bestaat niet.";
            const bool on_parts = !parts.empty() && (type == "remove" || type == "filament");
            if (on_parts) {
                if (chosen.size() != 1) return "Onderdelen moeten bij een object horen.";
                for (int part : parts)
                    if (size_t(part) >= objects[chosen[0]]->volumes.size()) return "Een onderdeel bestaat niet.";
            }
            if (chosen.empty() && type != "set" && type != "orient" && type != "arrange" && type != "slice") return "Het is niet duidelijk om welk object het gaat.";
            if (type != "set" && type != "slice" && objects.empty()) return "Er staat geen object op het printbed.";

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
                    if (object->is_cut()) return "Objecten met snijverbindingen worden niet ondersteund.";
                    if (parts.empty()) {
                        if (!removed.count(index)) add(index, -1).detail = object->volumes.size() > 1 ? "heel object, " + parts_text(int(object->volumes.size())) : wxString("heel object");
                        removed[index].clear();
                        continue;
                    }
                    if (object->instances.size() != 1) return L"Onderdelen van een object met meerdere kopie\x00EBn worden niet ondersteund.";
                    if (removed.count(index) && removed[index].empty()) continue;
                    for (int part : parts) {
                        if (!object->volumes[part]->is_model_part()) return "Alleen solide onderdelen kunnen worden verwijderd.";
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
                const wxString                refusal = read_setting(key, action["value"], option);
                if (!refusal.empty()) return refusal;
                if (!chosen.empty() && !per_object(key)) return setting_name(key) + " geldt altijd voor het hele project.";
                std::vector<int> targets = chosen;
                if (targets.empty()) targets.push_back(-1);
                for (int index : targets) {
                    const bool        own    = index >= 0 && objects[index]->config.has(key);
                    const std::string before = own ? objects[index]->config.opt_serialize(key) : print_config().opt_serialize(key);
                    if (before == option->serialize()) continue; // already so
                    Step &step  = add(index, -1);
                    step.setting = key;
                    step.value   = option->serialize();
                    step.title   = setting_name(key) + (index >= 0 ? " (" + object_name(index) + ")" : wxString());
                    step.detail  = shown_value(key, before) + L" \x2192 " + shown_value(key, step.value);
                }
            } else if (type == "filament") {
                const int slot = int(amount.x());
                if (slot != amount.x() || slot < 1 || size_t(slot) > filaments.size()) return "Dat filament zit niet in het project.";
                for (int index : chosen) {
                    std::vector<int> targets = parts;
                    // An object with one part keeps its filament on the object.
                    if (targets.empty() || objects[index]->volumes.size() == 1) targets = {-1};
                    for (int part : targets) {
                        if (part >= 0 && !objects[index]->volumes[part]->is_model_part() && !objects[index]->volumes[part]->is_modifier()) return "Dit onderdeel heeft geen filament.";
                        const int before = part >= 0 ? state[index]["parts"][part]["slot"].get<int>() : objects[index]->config.has("extruder") ? objects[index]->config.opt_int("extruder") : 1;
                        Step &step = add(index, part);
                        step.slot      = slot;
                        step.detail    = wxString::Format(L"filament %d \x2192 %d", before, slot);
                        step.filaments = Json::array({filaments[slot - 1]});
                    }
                }
            } else if (type == "rotate" || type == "scale" || type == "move") {
                for (int index : chosen) {
                    const auto object = objects[index];
                    if (object->is_cut() && type == "scale") return "Objecten met snijverbindingen kunnen niet worden geschaald.";
                    if (object->instances.empty()) return "Een object bestaat niet.";
                    Step &step = add(index, -1);
                    if (type == "scale") {
                        if (step.amount.y() == 0 && step.amount.z() == 0) step.amount = Vec3d::Constant(amount.x());
                        if (step.amount.minCoeff() < 1 || step.amount.maxCoeff() > 10000) return "Schalen kan van 1% tot 10000%.";
                        const auto &old = object->instances.front()->get_transformation();
                        if (!old.has_skew() && Geometry::Transformation(transform(step, Vec3d::Zero()) * old.get_matrix()).has_skew())
                            return object_name(index) + " staat gedraaid en kan alleen in alle richtingen evenveel worden geschaald.";
                        step.detail = step.amount.x() == step.amount.y() && step.amount.y() == step.amount.z() ? "schaal " + number(step.amount.x()) + "%" :
                                      "schaal X " + number(step.amount.x()) + "%, Y " + number(step.amount.y()) + "%, Z " + number(step.amount.z()) + "%";
                    } else {
                        const bool turns = type == "rotate";
                        if (!turns) step.amount.z() = 0;
                        if (step.amount.isZero()) return turns ? "Er is geen draaiing opgegeven." : "Er is geen verplaatsing opgegeven.";
                        if (step.amount.cwiseAbs().maxCoeff() > (turns ? 360 : 2000)) return turns ? "Draaien kan tot 360 graden." : "Dat is te ver om te verplaatsen.";
                        wxString text;
                        for (int axis = 0; axis < 3; ++axis)
                            if (step.amount[axis] != 0)
                                text += (text.empty() ? "" : ", ") + wxString("XYZ"[axis]) + " " + (step.amount[axis] > 0 ? "+" : "") + number(step.amount[axis]) + (turns ? wxString(L"\x00B0") : wxString(" mm"));
                        step.detail = (turns ? "draai " : "verplaats ") + text;
                    }
                }
            } else if (type == "copy") {
                const int copies = int(amount.x());
                if (copies != amount.x() || copies < 1 || copies * chosen.size() > 50) return L"Er kunnen 1 tot 50 kopie\x00EBn tegelijk bij.";
                for (int index : chosen) {
                    if (objects[index]->is_cut()) return "Objecten met snijverbindingen worden niet ondersteund.";
                    add(index, -1).detail = wxString::Format(copies == 1 ? L"%d kopie erbij" : L"%d kopie\x00EBn erbij", copies);
                }
            } else {
                Step &step = add(-1, -1);
                step.objects = chosen;
                if (type == "orient") {
                    for (int index : step.objects) step.ids.push_back(objects[index]->id().id);
                    step.title = L"Automatisch ori\x00EBnteren";
                    if (step.objects.size() == 1) step.detail = object_name(step.objects[0]);
                    else step.detail = step.objects.empty() ? wxString("alle objecten") : wxString::Format("%d objecten", int(step.objects.size()));
                } else if (type == "arrange") {
                    step.title  = "Schikken";
                    step.detail = "huidig printbed";
                } else
                    step.title = "Slicen";
            }
            if (steps.size() > 200) return L"Dit zijn te veel wijzigingen in \x00E9\x00E9n keer.";
        }

        for (const auto &[index, parts] : removed) {
            const auto &volumes = objects[index]->volumes;
            const auto  solids  = std::count_if(volumes.begin(), volumes.end(), [](const ModelVolume *v) { return v->is_model_part(); });
            if (parts.size() >= size_t(solids)) return "Er moet minstens een solide onderdeel overblijven.";
        }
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
                if (gone != removed.end() && (gone->second.empty() || gone->second.count(step.part))) return "Het voorstel wijzigt iets wat ook wordt verwijderd.";
            }
        }
        // The app has a fixed order: remove, change, copy, orient, arrange, slice.
        static const std::vector<std::string> order = {"remove", "set", "filament", "rotate", "scale", "move", "copy", "orient", "arrange", "slice"};
        auto rank = [](const Step &step) {
            const auto position = std::find(order.begin(), order.end(), step.type) - order.begin();
            return position >= 1 && position <= 5 ? 1 : position; // changes keep the order in which they were proposed
        };
        std::stable_sort(steps.begin(), steps.end(), [&](const Step &a, const Step &b) { return rank(a) < rank(b); });
        for (const char *once : {"orient", "arrange", "slice"})
            if (std::count_if(steps.begin(), steps.end(), [once](const Step &step) { return step.type == once; }) > 1) return "Het voorstel bevat een stap dubbel.";
        return {};
    }

    // Carries out the steps that change the model at once, as one step of the undo history.
    static void change_model(Plater *p, const std::vector<Step> &steps)
    {
        auto  list    = wxGetApp().obj_list();
        auto &objects = p->model().objects;
        auto  index_of = [&objects](const ModelObject *object) { return size_t(std::find(objects.begin(), objects.end(), object) - objects.begin()); };

        // Removing comes first and shifts every index, so remember what the others are about.
        struct Target { const Step *step; ModelObject *object; ModelVolume *part; };
        std::vector<Target>        targets;
        std::vector<ItemForDelete> items;
        for (const auto &step : steps) {
            if (step.runs_later() || !step.changes_model()) continue;
            if (step.type == "remove")
                items.emplace_back(step.part >= 0 ? itVolume : itObject, step.object, step.part);
            else
                targets.push_back({&step, objects[step.object], step.part >= 0 ? objects[step.object]->volumes[step.part] : nullptr});
        }
        if (items.empty() && targets.empty()) return;

        Plater::TakeSnapshot snapshot(p, "AI-assistent");
        if (!items.empty()) {
            std::sort(items.begin(), items.end(), [](const ItemForDelete &a, const ItemForDelete &b) { return std::tie(a.obj_idx, a.sub_obj_idx) < std::tie(b.obj_idx, b.sub_obj_idx); });
            list->delete_from_model_and_list(items);
            p->update();
        }

        std::set<ModelObject *> changed;
        bool                    colours = false;
        for (const auto &[step, object, part] : targets) {
            if (step->type == "copy") continue;
            changed.insert(object);
            if (step->type == "set") {
                std::unique_ptr<ConfigOption> option(print_config().option(step->setting)->clone());
                option->deserialize(step->value);
                object->config.set_key_value(step->setting, option.release());
                ObjectVolumeID id;
                id.object = object;
                list->object_config_options_changed(id);
            } else if (step->type == "filament") {
                colours = true;
                const bool whole = !part || object->volumes.size() == 1; // the others can be removed just now
                auto &config = whole ? object->config : part->config;
                config.set_key_value("extruder", new ConfigOptionInt(step->slot));
                if (whole) // like the object list: the whole object, so also its parts
                    for (auto volume : object->volumes)
                        if (volume->is_model_part()) volume->config.erase("extruder");
            } else {
                for (size_t i = 0; i < object->instances.size(); ++i) {
                    const Vec3d center = object->instance_bounding_box(i).center();
                    object->instances[i]->set_transformation(Geometry::Transformation(transform(*step, center) * object->instances[i]->get_matrix()));
                }
                object->invalidate_bounding_box();
                if (step->type != "move") object->ensure_on_bed();
            }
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

        for (const auto &target : targets) {
            if (target.step->type != "copy") continue;
            auto &selection = p->get_view3D_canvas3D()->get_selection();
            selection.clear();
            selection.add_object(unsigned(index_of(target.object)));
            selection.clone(int(target.step->amount.x()));
        }
        p->update();
    }

    // The settings of the process are not part of the undo history of Bambu Studio, so keep what changed.
    struct SettingsChange
    {
        std::string        preset;
        DynamicPrintConfig before, after; // only what changed, including what Bambu Studio changed along
        bool               empty() const { return before.empty(); }
    };

    static void load_settings(const DynamicPrintConfig &settings)
    {
        if (auto tab = wxGetApp().get_tab(Preset::TYPE_PRINT)) tab->load_config(settings);
    }

    static SettingsChange change_settings(const std::vector<Step> &steps)
    {
        SettingsChange           change;
        const DynamicPrintConfig before = print_config();
        DynamicPrintConfig       wanted;
        for (const auto &step : steps) {
            if (step.type != "set" || step.object >= 0) continue;
            std::unique_ptr<ConfigOption> option(before.option(step.setting)->clone());
            option->deserialize(step.value);
            wanted.set_key_value(step.setting, option.release());
        }
        if (wanted.empty()) return change;
        load_settings(wanted); // Bambu Studio can ask a question or adapt related settings here
        change.preset = wxGetApp().preset_bundle->prints.get_edited_preset().name;
        for (const auto &key : before.diff(print_config())) {
            change.before.set_key_value(key, before.option(key)->clone());
            change.after.set_key_value(key, print_config().option(key)->clone());
        }
        return change;
    }

    // Puts back what still has the value the assistant gave it. Returns whether that was everything.
    static bool restore_settings(const SettingsChange &change)
    {
        if (change.empty()) return true;
        if (wxGetApp().preset_bundle->prints.get_edited_preset().name != change.preset) return false;
        DynamicPrintConfig back;
        for (const auto &key : change.before.keys())
            if (*print_config().option(key) == *change.after.option(key)) back.set_key_value(key, change.before.option(key)->clone());
        load_settings(back);
        for (const auto &key : change.before.keys())
            if (*print_config().option(key) != *change.before.option(key)) return false;
        return true;
    }

    // What came out differently than proposed.
    static wxString differences(const std::vector<Step> &steps, const SettingsChange &change)
    {
        wxString text;
        std::set<std::string> asked;
        for (const auto &step : steps) {
            if (step.type != "set" || step.object >= 0) continue;
            asked.insert(step.setting);
            const std::string now = print_config().opt_serialize(step.setting);
            if (now != step.value) text += " Bambu Studio maakte van " + setting_name(step.setting) + ": " + shown_value(step.setting, now) + ".";
        }
        wxString along;
        for (const auto &key : change.after.keys())
            if (!asked.count(key)) along += (along.empty() ? "" : ", ") + setting_name(key) + " (" + shown_value(key, change.after.opt_serialize(key)) + ")";
        if (!along.empty()) text += " Ook aangepast door Bambu Studio: " + along + ".";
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
        return {{"seconds", std::round(stats.modes[0].time)}, {"grams", std::round(grams * 100) / 100}, {"filament_changes", stats.total_filament_changes},
                {"tower_mm3", sum(stats.wipe_tower_volumes_per_extruder)}, {"flush_mm3", sum(stats.flush_per_filament)}, {"total_mm3", sum(stats.total_volumes_per_extruder)}};
    }
    static wxString stats_text(const Json &stats)
    {
        const int minutes = int(std::lround(stats["seconds"].get<double>() / 60));
        const wxString time = minutes < 60 ? wxString::Format("%d min", minutes) : wxString::Format("%d u", minutes / 60) + (minutes % 60 ? wxString::Format(" %d min", minutes % 60) : wxString());
        return time + ", " + number(stats["grams"]) + " g filament";
    }
};

}} // namespace Slic3r::GUI
