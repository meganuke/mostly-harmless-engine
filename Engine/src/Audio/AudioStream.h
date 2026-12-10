#pragma once

// Internal music-stream helpers (main-thread AL + worker decode). Not public API.

namespace mh::audio::detail
{

void musicUpdate();
void musicShutdown();
void musicApplySourceGain(float gain);
bool musicIsPlaying();

} // namespace mh::audio::detail
