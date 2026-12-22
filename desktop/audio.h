// Escher desktop: sound card and audio files, by way of miniaudio.
#ifndef ESCHER_DESKTOP_AUDIO_H_
#define ESCHER_DESKTOP_AUDIO_H_
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#include <string>
#include <vector>

#include "miniaudio.h"

/// A recording (WAV, FLAC or MP3) as 16 kHz mono in +-1; empty if it cannot be
/// read.
std::vector<float> LoadAudio(const std::string& path);

#endif  // ESCHER_DESKTOP_AUDIO_H_
