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
// What goes with the file: the compressed copies of an image (<file>.bc7s.dds,
// <file>.bc7l.dds). What is not looked at: the sources of the project's behaviours, which
// may name the file in a string (they are listed, not changed); files that are not JSON
// (a font's .fnt names its page by itself); and the original in Source, which stays where
// it is, named by project.json as before.
struct ProjectFileMove
{
    bool ok = false;
    // Why it was not done. Nothing was changed then.
    std::string error;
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
// that is empty, leaves the project, or lies in Source, Build, Behaviours, a Web folder or a
// folder whose name begins with a dot; project.json, input.json and scene.json of the
// project's folder; a file that is not there or is a folder; a place that is taken, or whose
// folder is not there; a name with another extension.
ProjectFileMove moveProjectFile(const std::filesystem::path& projectRoot, const std::string& from, const std::string& to);
// Why a move would be refused, or empty when it would be done. Changes nothing.
std::string checkProjectFileMove(const std::filesystem::path& projectRoot, const std::string& from, const std::string& to);
