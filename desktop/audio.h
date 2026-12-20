// Escher desktop: sound card and audio files, by way of miniaudio.
#pragma once
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#include "miniaudio.h"

#include <string>
#include <vector>

/// A recording (WAV, FLAC or MP3) as 16 kHz mono in +-1; empty if it cannot be read.
std::vector<float> load_audio(const std::string &path);
