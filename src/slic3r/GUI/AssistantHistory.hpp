#pragma once
// Earlier conversations with the assistant, one file each in a folder of this computer. They hold what the panel
// showed and what the providers are told about it, without photos. Uses neither libslic3r nor wxWidgets.
#include "nlohmann/json.hpp"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace Slic3r { namespace GUI {

class AssistantHistory
{
public:
    using Json = nlohmann::json;
    static constexpr size_t most = 50; // the oldest ones make room

    explicit AssistantHistory(std::filesystem::path folder) : m_folder(std::move(folder)) {}

    // Ids are times. Nothing else becomes part of a path.
    static bool is_id(const std::string &id) { return id.size() == 13 && std::all_of(id.begin(), id.end(), [](char c) { return c >= '0' && c <= '9'; }); }

    std::string new_id() const
    {
        auto time = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        std::error_code error;
        while (std::filesystem::exists(file(std::to_string(time)), error)) ++time;
        return std::to_string(time);
    }

    // The one that was used last comes first.
    std::vector<std::string> ids() const
    {
        std::vector<std::pair<std::filesystem::file_time_type, std::string>> found;
        std::error_code          error;
        for (std::filesystem::directory_iterator it(m_folder, error), end; !error && it != end; it.increment(error))
            if (it->path().extension() == ".json" && is_id(it->path().stem().u8string())) {
                std::error_code unknown;
                found.emplace_back(std::filesystem::last_write_time(it->path(), unknown), it->path().stem().u8string());
            }
        std::sort(found.rbegin(), found.rend());
        std::vector<std::string> ids;
        for (auto &one : found) ids.push_back(std::move(one.second));
        return ids;
    }

    // What to show in a list: id, title, project and time, for every one that can be read.
    Json list() const
    {
        Json rows = Json::array();
        for (const auto &id : ids()) {
            const Json chat = load(id);
            if (chat.is_object()) rows.push_back({{"id", id}, {"title", chat["title"]}, {"project", chat["project"]}, {"time", chat["time"]}});
        }
        return rows;
    }

    // Whether the drive of a file is there. Without it a file that cannot be seen is not gone, only out of reach.
    static bool reachable(const std::filesystem::path &file)
    {
        std::error_code error;
        for (const char *mounts : {"/media", "/run/media", "/mnt", "/net", "/Volumes"}) {
            const std::filesystem::path under(mounts);
            if (std::mismatch(under.begin(), under.end(), file.begin(), file.end()).first == under.end()) return std::filesystem::exists(file.parent_path(), error);
        }
        auto root = file.root_path();
        // Of a folder on the network only the share can be looked at, not the computer it is on.
        if (const auto name = file.root_name().native(); name.size() > 2 && !file.relative_path().empty()) root /= *file.relative_path().begin();
        return root.empty() || std::filesystem::exists(root, error);
    }

    // The last conversation about this project file, or nothing. One about a file with the same name counts if that file is
    // gone, because then it was moved here.
    std::string last_about(const std::string &project_file) const
    {
        if (project_file.empty()) return {};
        const auto  path = std::filesystem::u8path(project_file);
        std::string moved;
        for (const auto &id : ids()) {
            const Json chat = load(id);
            if (!chat.is_object() || !chat.contains("file") || !chat["file"].is_string()) continue;
            const std::string &about = chat["file"].get_ref<const std::string &>();
            if (about == project_file) return id;
            std::error_code error;
            const auto      then = std::filesystem::u8path(about);
            if (moved.empty() && then.filename() == path.filename() && reachable(then) && !std::filesystem::exists(then, error) && !error) moved = id;
        }
        return moved;
    }

    bool save(const std::string &id, const Json &chat) const
    {
        if (!is_id(id)) return false;
        std::error_code error;
        std::filesystem::create_directories(m_folder, error);
        // In a new file first, so a crash or a full disk does not damage what was there.
        auto fresh = file(id);
        fresh += ".new";
        {
            std::ofstream stream(fresh, std::ios::binary);
            stream << chat.dump(-1, ' ', false, Json::error_handler_t::replace);
            stream.close();
            if (!stream) {
                std::filesystem::remove(fresh, error);
                return false;
            }
        }
        for (int attempt = 0; attempt < 5; ++attempt) { // another window or a virus scanner can hold the old one for a moment
            if (attempt) std::this_thread::sleep_for(std::chrono::milliseconds(20));
            std::filesystem::rename(fresh, file(id), error);
            if (!error) break;
        }
        if (error) {
            std::filesystem::remove(fresh, error);
            return false;
        }
        const auto all = ids();
        for (size_t i = most; i < all.size(); ++i) remove(all[i]);
        return true;
    }

    // Nothing if it is not there or damaged.
    Json load(const std::string &id) const
    {
        std::error_code error;
        if (!is_id(id) || std::filesystem::file_size(file(id), error) > 8000000 || error) return nullptr;
        std::ifstream stream(file(id), std::ios::binary);
        const Json    chat = Json::parse(stream, nullptr, false);
        auto          text = [](const Json &row, const char *key) { return row.is_object() && row.contains(key) && row[key].is_string(); };
        if (!text(chat, "title") || !text(chat, "project") || !chat.contains("time") || !chat["time"].is_number_integer()) return nullptr;
        for (const char *key : {"messages", "conversation"})
            if (!chat.contains(key) || !chat[key].is_array()) return nullptr;
        for (const auto &message : chat["messages"]) {
            if (!text(message, "kind")) return nullptr;
            const std::string kind = message["kind"];
            if ((kind == "user" || kind == "answer" || kind == "note") && !text(message, "text")) return nullptr;
            if ((kind == "answer" || kind == "switch") && !text(message, "by")) return nullptr;
            if (kind == "done" && (!text(message, "title") || !text(message, "detail"))) return nullptr;
            if (kind == "compare" && (!message.contains("rows") || !message["rows"].is_array())) return nullptr;
        }
        for (const auto &turn : chat["conversation"])
            if (!text(turn, "from") || !text(turn, "text")) return nullptr;
        return chat;
    }

    // When it was last written, to notice that another window did that. Nothing if it is not there.
    std::optional<std::filesystem::file_time_type> written(const std::string &id) const
    {
        std::error_code error;
        if (!is_id(id)) return {};
        const auto time = std::filesystem::last_write_time(file(id), error);
        return error ? std::nullopt : std::make_optional(time);
    }

    bool remove(const std::string &id) const
    {
        std::error_code error;
        if (!is_id(id)) return false;
        auto fresh = file(id); // of a save that was cut short
        fresh += ".new";
        std::filesystem::remove(fresh, error);
        return std::filesystem::remove(file(id), error);
    }

private:
    std::filesystem::path file(const std::string &id) const { return m_folder / (id + ".json"); }

    std::filesystem::path m_folder;
};

}} // namespace Slic3r::GUI
