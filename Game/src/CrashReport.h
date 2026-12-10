#pragma once

// Opens game.log beside the executable and installs the crash filter.
// Call before any log line.
void installCrashReport();

// Puts the crash filter back. Startup libraries may replace it.
void armCrashReport();
