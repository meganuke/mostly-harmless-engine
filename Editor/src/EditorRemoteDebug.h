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
// game takes. Blocks until the answer or the timeout; a timeout drops the connection.
bool remoteDebugRequest(const nlohmann::json& body, nlohmann::json& response, std::string& error, int timeoutMs);
