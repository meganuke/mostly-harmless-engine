#pragma once

// ImGui's settings for EditorTests (IMGUI_USER_CONFIG). An assertion of ImGui's is a failed
// test in Debug and in Release, with its text on the screen, and not a dialog that waits for
// someone. And ImGui tells of every item it lays out (UiHarness reads that).

void editorTestsImGuiAssert(const char* expression, const char* file, int line);

#define IM_ASSERT(_EXPR)                                        \
    do                                                          \
    {                                                           \
        if (!(_EXPR))                                           \
        {                                                       \
            editorTestsImGuiAssert(#_EXPR, __FILE__, __LINE__); \
        }                                                       \
    } while (0)

#define IMGUI_ENABLE_TEST_ENGINE
