#pragma once

#include <filesystem>
#include <string>

// Videos into a project (docs/video.md): an MPEG-1 .mpg is copied as it is; any other video is
// converted to one with ffmpeg, when ffmpeg is installed.

// .mpg or .mpeg.
bool isMpegVideoFile(const std::filesystem::path& path);
// A video ffmpeg is asked to convert: .mp4, .mov, .webm, .avi, .mkv, .m4v, .wmv, .flv, .ogv.
bool isConvertibleVideoFile(const std::filesystem::path& path);

// The MH_FFMPEG variable when it names a file, else ffmpeg(.exe) on the PATH. Empty when none.
std::filesystem::path findFfmpeg();

struct VideoConvertOptions
{
    // MPEG-1 has a few frame rates: 24, 25, 30, 50 or 60 (others become 30).
    int frameRate = 30;
    // Wider pictures are scaled down to this, keeping their shape. Decoding a big MPEG-1 picture
    // costs milliseconds every frame on the CPU.
    int maxWidth = 1280;
    // ffmpeg's -q:v, 2 (best, biggest) to 31 (worst, smallest).
    int quality = 4;
};

// The ffmpeg arguments for a conversion, after the program name.
std::wstring ffmpegConvertArguments(
    const std::filesystem::path& source,
    const std::filesystem::path& target,
    const VideoConvertOptions& options);

// Runs ffmpeg and waits for it. False with what ffmpeg said (its last lines) or why it could
// not start.
bool convertVideoToMpeg1(
    const std::filesystem::path& ffmpeg,
    const std::filesystem::path& source,
    const std::filesystem::path& target,
    const VideoConvertOptions& options,
    std::string& error);
