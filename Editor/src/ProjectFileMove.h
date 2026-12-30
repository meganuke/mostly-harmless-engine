#pragma once

#include <filesystem>
#include <string>
#include <vector>

// A file of a project moved to another place in it, or given another name, with every JSON
// file of the project that names it rewritten to name it where it is now: the library in
// project.json, the scenes, the prefabs, the UI documents. It knows nothing of the editor:
// the content browser and the move_file command are built on it, and EditorTests runs it on
// a folder of its own.
//
// A JSON file names the file by a string that is its path from that JSON's folder or from
// the project's folder, with either kind of slash; the new string is the path from the same
// folder. Only those strings change: the rest of each JSON file is left as it was written,
// byte for byte, when the string is found in it as it is (and written again whole when it
// is not).
//
// A name is read as the engine reads it. A UI document (a JSON file with "widgets") looks
// beside itself first, then, for a bare file name, under ui/, then from the project's
// folder. Any other file names what it uses from the project's folder, and from its own
// only what is not found there; but for a scene's "document", which is beside the scene.
// The first of those places that has a file is the one the string means, so a string that
// names another file of that path is left alone. A font may be named without its
// extension, by a value whose key has "font" in it: the engine tries .ttf, .otf, .ttc and
// then .fnt, so the name is the file's only when no earlier one of those is there, and it
// is still named without it. A string is changed in the place it was found: the same text
// elsewhere in the file, where it names nothing, stays. The JSON files read are the .json,
// the puppets (.mhpuppet) and the clips (.mhclip). A puppet is moved to another folder
// unless it names a file from its own.
//
// What goes with the file: the compressed copies of an image (<file>.bc7s.dds,
// <file>.bc7l.dds), which are the texture itself in a project that keeps its textures
// compressed and has no image any more: the image is then moved by its name, or by the
// name of either copy. What is not looked at: the sources of the project's behaviours, which
// may name the file in a string (they are listed, not changed); files that are not JSON
// (a font's .fnt names its page by itself); and the original in Source, which stays where
// it is, named by project.json as before.
struct ProjectFileMove
{
    bool ok = false;
    // The file is where it was asked to go. False: nothing was changed, and `error` says
    // why. A move is done whole or not at all: when a file that goes with it does not move,
    // or a JSON file that names it cannot be written, what was done is taken back. True
    // with `ok` false: that could not all be taken back (`error` says what stopped it).
    bool moved = false;
    std::string error;
    // The file as it was moved, from the project's folder: the image, when a compressed
    // copy was named.
    std::string from;
    std::string to;
    // The files that went with it, as they are named now, from the project's folder.
    std::vector<std::string> alsoMoved;
    // The JSON files that named it and name it where it is now, from the project's folder
    // (one that was itself the file moved is given by its new name), and how many times
    // they named it in all.
    std::vector<std::string> rewritten;
    int references = 0;
    // The sources under Behaviours that have the old path in them, from the project's
    // folder: not changed.
    std::vector<std::string> code;
};

// `from` and `to` are paths from the project's folder. Refused, with nothing changed: a path
// that is empty, leaves the project, has a part that ends in a full stop or a blank, or lies
// in Source, Build, Behaviours or Web of the project's folder (in any case of their
// letters) or in a folder whose name begins with a dot; a file the engine
// opens by a name of its own (project.json, input.json, scene.json and startup.txt of the
// project's folder, ui/pause.json, the two fonts ui/fonts/DejaVuSans.ttf and
// ui/fonts/default.fnt, and what is under locale/ and shaders/); a file that is not there
// or is a folder; a place that is taken, or whose folder is not there; a name with another
// extension; and a JSON file of the project that cannot be read at that moment, since it
// may name the file.
ProjectFileMove moveProjectFile(const std::filesystem::path& projectRoot, const std::string& from, const std::string& to);
// Why a move would be refused, or empty when it would be done. Changes nothing.
std::string checkProjectFileMove(const std::filesystem::path& projectRoot, const std::string& from, const std::string& to);
