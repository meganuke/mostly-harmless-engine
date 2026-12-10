#pragma once

#include "PuppetImport.h"

#include <filesystem>
#include <string>

namespace mh::editor
{

// True for the files importPuppetFromInochi reads: .inp and .inx.
bool isInochiPuppetFile(const std::filesystem::path& path);

// Makes a puppet (PuppetAsset.h) of an Inochi2D model, a .inp or a .inx: its parts are
// the pieces, in the order the model draws them; its textures are packed into one atlas
// (made smaller when they do not fit one of 4096); its parameters are the puppet's, a
// two-axis one as two ("<name> X" and "<name> Y"). What each parameter does to a part, its
// own deforms and transforms and those of the nodes above it, is measured at each of its
// keys and written as a layer of that piece (PuppetLayer): the layers add up as Inochi2D's
// bindings do. Masks become clips, Multiply parts and composites multiply. The model's
// physics becomes springs of its life, with blinking, breathing and the look.
//
// Writes Content/<name>.mhpuppet and Content/<name>_atlas.png under projectDir, over any
// that are there. pixelsPerUnit 0: the model is 1.6 metres tall.
PuppetImportResult importPuppetFromInochi(
    const std::filesystem::path& file, const std::filesystem::path& projectDir, const std::string& name, float pixelsPerUnit);

} // namespace mh::editor
