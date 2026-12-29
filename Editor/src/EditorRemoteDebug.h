#pragma once

#include <nlohmann/json.hpp>

#include <string>

void drawRemoteDebugMenuItem();
void drawRemoteDebugWindow();
void shutdownRemoteDebug();
void drawRemoteDebugPlayControls();

// True while the panel is connected. Hierarchy and Inspector then show the running game.
bool remoteDebugShowsGameScene();
void drawRemoteGameHierarchy();
void drawRemoteGameInspector();

// For the MCP host. Play goes on over the next frames (texture compression, then the game,
// then the connection): the state says where it is. port 0 keeps the panel's.
nlohmann::json remoteDebugState();
void remoteDebugPlay(int port);
void remoteDebugStop();
// One request to the running game over the panel's connection, which is the only one the
// game takes. Blocks until the answer or the timeout. A timeout keeps the connection: the
// game is waited for from then on, and a request made meanwhile answers game_loading.
bool remoteDebugRequest(const nlohmann::json& body, nlohmann::json& response, std::string& error, int timeoutMs);
// Live preview: with it on, the editor asks the running game to read a scene again each
// time that scene is saved. Off by default.
bool& remoteDebugLivePreview();
// Asks the connected game to load a scene of the project again from its file ("" for the
// one it shows). False when no game is connected or it refused.
bool remoteDebugReloadScene(const std::string& sceneFile);
