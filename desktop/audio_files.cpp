// Escher desktop: miniaudio's implementation, and reading audio files.
#define MINIAUDIO_IMPLEMENTATION
#include "audio.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

std::vector<float> load_audio(const std::string &path) {
    std::vector<float> out;
    ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32, 1, 16000);
    ma_decoder dec;
#ifdef _WIN32
    int n = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, &w[0], n);
    if (ma_decoder_init_file_w(w.c_str(), &cfg, &dec) != MA_SUCCESS) return out;
#else
    if (ma_decoder_init_file(path.c_str(), &cfg, &dec) != MA_SUCCESS) return out;
#endif
    float buf[4096];
    for (;;) {
        ma_uint64 got = 0;
        ma_result r = ma_decoder_read_pcm_frames(&dec, buf, 4096, &got);
        out.insert(out.end(), buf, buf + got);
        if (r != MA_SUCCESS || got < 4096) break;
    }
    ma_decoder_uninit(&dec);
    return out;
}
