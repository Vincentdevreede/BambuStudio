#pragma once

#include <functional>

namespace Slic3r { namespace GUI {
// Counts how often the project was replaced (new, open, delete all). The assistant compares it to
// drop a conversation, a running request or a proposal that belongs to the previous project.
inline unsigned assistant_project_epoch = 0;

// Ends a comparison, so that settings the assistant only tries out do not end up in a file, a print or a profile.
// Returns whether there was one. The plate is no longer sliced then.
inline std::function<bool()> assistant_ends_trial;
// Whether such settings are active now, so that a backup has to wait.
inline std::function<bool()> assistant_holds_backup;

// For the button at the right edge of the 3D view.
inline std::function<void()> assistant_toggle;
inline bool                  assistant_is_open = false;
}} // namespace Slic3r::GUI
