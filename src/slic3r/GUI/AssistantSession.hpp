#pragma once

#include <functional>

// The systems that have the panel. The rest of the program also runs without it.
#if defined(_WIN32) || defined(__linux__)
#define ASSISTANT_PANEL
#endif

namespace Slic3r { namespace GUI {
// Counts how often the project was replaced (new, open, delete all). The assistant compares it to
// drop a conversation, a running request or a proposal that belongs to the previous project.
inline unsigned assistant_project_epoch = 0;

// Called before the project is saved, so that settings the assistant only tries out do not end up in it.
inline std::function<void()> assistant_before_save;
// Whether such settings are active now, so that a backup has to wait.
inline std::function<bool()> assistant_holds_backup;
}} // namespace Slic3r::GUI
