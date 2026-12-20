// Escher desktop: the audio engine. Speech -> Escher transmitter -> simulated
// radio link -> Escher receiver -> speaker, all in real time. The same as
// app/Engine.swift in the Mac app.
#pragma once
#include "escher.h"
#include "radiosim.h"
#include "ring.h"

#include <atomic>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

enum Listen { LISTEN_ESCHER, LISTEN_FM, LISTEN_ORIGINAL, LISTEN_ON_AIR, LISTEN_COUNT };
enum Fading { FADING_NONE, FADING_WALKING, FADING_CAR_2M, FADING_CAR_70CM, FADING_AIRCRAFT, FADING_COUNT };
enum Noise { NOISE_PLAIN, NOISE_IGNITION, NOISE_POWER_LINE, NOISE_COUNT };
extern const char *const LISTEN_LABELS[LISTEN_COUNT];
extern const char *const FADING_LABELS[FADING_COUNT];
extern const float FADING_HZ[FADING_COUNT];
extern const char *const NOISE_LABELS[NOISE_COUNT];

/// Everything the audio thread needs to know, copied as a whole.
struct Controls {
    double cn0 = 43, tuning = 0;
    int fading = FADING_NONE, noise = NOISE_PLAIN, listen = LISTEN_ESCHER;
    bool hills = false, gaps = false, pass = false;
    bool speaker = false;                 // receive from an FM radio's loudspeaker, not from I/Q
    std::string call = "W1AW", grid = "FN31PR";
};

struct Voice {
    std::string name, path;
};

/// What the window shows, made by the audio thread.
struct Snapshot {
    uint64_t serial = 0;                  // goes up with every change
    escher_status_t status{};
    std::string heard;
    bool bad_id = false;
    std::vector<float> spectrum;          // dB, SPAN points over 24 kHz
    std::deque<std::vector<float>> waterfall;   // newest last
};

struct ma_device;
namespace platform { class Thread; }

class Engine {
public:
    static constexpr int STEP = 960;      // speech samples worked on at a time, 60 ms
    static constexpr int SIGNAL_STEP = STEP * 3 / 2;   // signal samples in the same time
    static constexpr int SPAN = 512;      // points in the spectrum, 24 kHz wide
    static constexpr int ROWS = 100;      // of the waterfall, 12 s

    explicit Engine(const std::string &weights);   // path of escher.bin
    ~Engine();

    bool ready() const { return codec_ != nullptr; }
    std::string error() const;
    void set_error(const std::string &e);

    Controls controls() const;
    void set_controls(const Controls &c);

    const std::vector<Voice> &voices() const { return voices_; }
    int voice() const { return voice_; }
    void select_voice(int i);
    /// Opens a recording (WAV, FLAC or MP3) and plays it. False on failure, with error().
    bool open(const std::string &path);

    bool use_mic() const { return use_mic_; }
    void set_use_mic(bool on);
    void set_mute(bool on) { mute_ = on; }

    bool running() const { return running_; }
    bool start();
    void stop();

    /// Copies the latest status if it changed since `into` was filled. True if it did.
    bool snapshot(Snapshot &into);

    /// No window, no sound card: `seconds` of the current voice through the
    /// chain as fast as it goes. Prints what the receiver did; 0 if it locked
    /// and read the callsign.
    int selftest(double seconds);

private:
    bool produce();                       // one step; false if there was no speech to send
    void work();
    void play(int i);
    static void callback(ma_device *d, void *out, const void *in, unsigned frames);

    escher_t *codec_ = nullptr;
    radiosim_t *link_ = nullptr, *link_fm_ = nullptr;
    fmvoice_t *fm_ = nullptr, *monitor_ = nullptr;
    fmradio_t *radio_ = nullptr;

    mutable std::mutex lock_;             // controls, sample, error, snapshot
    Controls shared_;
    std::vector<float> sample_;
    size_t sample_pos_ = 0;
    std::string error_;
    Snapshot snap_;

    std::vector<Voice> voices_;
    std::map<std::string, std::vector<float>> opened_;
    int voice_ = -1;
    std::atomic<bool> use_mic_{false}, mute_{false}, running_{false};

    Ring out_ring_{16000 * 2}, mic_ring_{16000 * 2};
    std::unique_ptr<ma_device> device_;
    std::unique_ptr<platform::Thread> worker_;

    // the audio thread's own
    std::vector<float> speech_, out_, dev_, iq_, iq_fm_, rx_, db_, audible_, queue_, view_;
    bool flowing_ = false, id_known_ = false;
    std::string id_call_, id_grid_;
    double phase_ = 0, pass_time_ = 0;
    int turn_ = 0;
};
