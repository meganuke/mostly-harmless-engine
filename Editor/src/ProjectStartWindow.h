#pragma once

#include "ProjectStart.h"

#include <functional>
#include <string>

// The start window (ProjectStart) on the screen: a window of its own, made and taken down
// before the editor makes its own, so the editor starts as it would with the project named
// on its command line.

enum class ProjectStartWindowResult
{
    // context.open took a project.
    Opened,
    // The user closed the window, or pressed Quit.
    Closed,
    // The window could not be made: `error` says why.
    Failed
};

struct ProjectStartWindowOptions
{
    // The window is made and drawn to, and not shown.
    bool hidden = false;
    // Called after each frame is drawn and before it is put on the screen, with the frame's
    // number from 0. False closes the window. Empty: the window stays until the user chooses.
    std::function<bool(int frame)> eachFrame;
};

ProjectStartWindowResult runProjectStartWindow(
    const ProjectStartContext& context, std::string& error, const ProjectStartWindowOptions& options = {});
