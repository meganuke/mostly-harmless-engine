#pragma once

#include "BlendImport.h"

// True for a .blend path. The cook reads the file itself; Assimp's loader writes no clips.
bool blendFileExtension(const std::filesystem::path& path);

// Mesh, armature skin, and one .mhclip per action. Textures stay with the caller.
ModelImportResult importBlendFile(const ModelImportRequest& request);

// IK and copy-rotation are solved while sampling actions. False bakes FCurves only.
void setBlendConstraintSolve(bool enabled);
