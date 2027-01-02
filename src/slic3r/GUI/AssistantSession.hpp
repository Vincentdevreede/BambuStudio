#pragma once

#include <functional>
#include <optional>
#include <string>

namespace Slic3r { namespace GUI {
// Counts how often the project was replaced (new, open, delete all). The assistant compares it to
// drop a conversation, a running request or a proposal that belongs to the previous project.
inline unsigned assistant_project_epoch = 0;
// Above 0 while a project is being opened. Plater::is_loading_project() is not enough: emptying the plate first resets it,
// and after that a question on the screen can still be open.
inline int assistant_project_loads = 0;

// Ends a comparison, so that settings the assistant only tries out do not end up in a file, a print or a profile.
// Returns whether there was one. The plate is no longer sliced then.
inline std::function<bool()> assistant_ends_trial;
// Whether such settings are active now, so that a backup has to wait.
inline std::function<bool()> assistant_holds_backup;

// The drawings of the assistant as they go into the project file, under this name. Nothing if the assistant was not open in
// this project: what the file had then stays.
inline constexpr const char                       *assistant_drawings_key = "MosuDrawings";
inline std::function<std::optional<std::string>()> assistant_drawings;

// The assistant clicks on Slice. With automatic grouping of the filaments Linux then goes on without asking, as the other systems always do.
inline bool assistant_slices = false;

// For the button at the right edge of the 3D view.
inline std::function<void()> assistant_toggle;
inline bool                  assistant_is_open = false;
}} // namespace Slic3r::GUI
