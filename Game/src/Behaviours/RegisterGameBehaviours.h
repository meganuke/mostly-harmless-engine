#pragma once

#if defined(_WIN32)
#if defined(GAME_BEHAVIOURS_BUILD)
#define GAME_BEHAVIOURS_API __declspec(dllexport)
#else
#define GAME_BEHAVIOURS_API __declspec(dllimport)
#endif
#else
#define GAME_BEHAVIOURS_API
#endif

// Registers Game behaviour types into mh::BehaviourRegistry.
// Exported from GameBehaviours.dll. The editor loads that DLL and can reload it.
extern "C" GAME_BEHAVIOURS_API void registerGameBehaviours();
