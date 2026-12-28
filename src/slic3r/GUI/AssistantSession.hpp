#pragma once

namespace Slic3r { namespace GUI {
// Counts how often the project was replaced (new, open, delete all). The assistant compares it to
// drop a conversation, a running request or a proposal that belongs to the previous project.
inline unsigned assistant_project_epoch = 0;
}} // namespace Slic3r::GUI
