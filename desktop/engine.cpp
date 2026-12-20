// Escher desktop: the audio engine. See engine.h.
#include "engine.h"

#include "audio.h"
#include "platform.h"

#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

const char *const LISTEN_LABELS[LISTEN_COUNT] = {"Escher", "FM, 5 kHz", "Original", "Escher on air"};
const char *const FADING_LABELS[FADING_COUNT] = {"Steady", "Walking", "Car, 2 m", "Car, 70 cm", "Aircraft"};
const float FADING_HZ[FADING_COUNT] = {0, 2, 13, 40, 120};
const char *const NOISE_LABELS[NOISE_COUNT] = {"Plain noise", "Ignition", "Power line"};

static std::string trim(const std::string &s) {
    size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

static void sleep_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

Engine::Engine(const std::string &weights) {
    if (weights.empty() || !(codec_ = escher_open(platform::fopen_path(weights).c_str()))) {
        error_ = "Cannot load the model weights (escher.bin).";
        return;
    }
    link_ = radiosim_open(1); link_fm_ = radiosim_open(1);          // same seed: the same fading for both
    fm_ = fmvoice_open(5000); monitor_ = fmvoice_open(2500); radio_ = fmradio_open();

    std::string sample = platform::find_resource("sample.wav");
    if (!sample.empty()) voices_.push_back({"Sample", sample});
    for (const auto &dir : platform::resource_dirs()) {
        auto clips = platform::list_dir(dir + "/voices", ".wav");
        if (clips.empty()) continue;
        for (const auto &c : clips) {
            std::string name = platform::stem(c);
            for (auto &ch : name) if (ch == '_') ch = ' ';
            voices_.push_back({name, c});
        }
        break;                            // the first folder that has voices
    }

    const int nmax = SIGNAL_STEP + 720;
    speech_.assign(STEP, 0); out_.assign(STEP, 0);
    dev_.assign(nmax, 0); iq_.assign(2 * nmax, 0); iq_fm_.assign(2 * nmax, 0);
    rx_.assign(ESCHER_RX_MAX_OUT(nmax), 0);
    db_.assign(SPAN, 0); audible_.assign(nmax, 0);
    view_.assign(4 * SIGNAL_STEP, 0);            // the last 120 ms, for the spectrum

    if (!voices_.empty()) select_voice(0);
}

Engine::~Engine() {
    stop();
    if (codec_) escher_close(codec_);
    if (link_) radiosim_close(link_);
    if (link_fm_) radiosim_close(link_fm_);
    if (fm_) fmvoice_close(fm_);
    if (monitor_) fmvoice_close(monitor_);
    if (radio_) fmradio_close(radio_);
}

std::string Engine::error() const { std::lock_guard<std::mutex> g(lock_); return error_; }
void Engine::set_error(const std::string &e) { std::lock_guard<std::mutex> g(lock_); error_ = e; }
Controls Engine::controls() const { std::lock_guard<std::mutex> g(lock_); return shared_; }
void Engine::set_controls(const Controls &c) { std::lock_guard<std::mutex> g(lock_); shared_ = c; }

void Engine::play(int i) {
    const Voice &v = voices_[(size_t)i];
    auto it = opened_.find(v.path);
    std::vector<float> s = it != opened_.end() ? it->second : load_audio(v.path);
    std::lock_guard<std::mutex> g(lock_);
    sample_ = std::move(s);
    sample_pos_ = 0;
}

void Engine::select_voice(int i) {
    if (i < 0 || i >= (int)voices_.size()) return;
    voice_ = i;
    play(i);
}

bool Engine::open(const std::string &path) {
    std::vector<float> s = load_audio(path);
    if (s.size() <= 16000) { set_error("That file could not be read, or is shorter than a second."); return false; }
    set_error("");
    opened_[path] = std::move(s);
    int i = 0;
    while (i < (int)voices_.size() && voices_[(size_t)i].path != path) i++;
    if (i == (int)voices_.size()) voices_.push_back({platform::stem(path), path});
    select_voice(i);
    return true;
}

void Engine::set_use_mic(bool on) {
    if (on == use_mic_) return;
    bool was = running_;
    if (was) stop();
    use_mic_ = on;
    if (was) start();
}

// ------------------------------------------------------------------- sound
void Engine::callback(ma_device *d, void *out, const void *in, unsigned frames) {
    Engine *e = static_cast<Engine *>(d->pUserData);
    if (in) e->mic_ring_.push(static_cast<const float *>(in), frames);
    if (out) {
        float *p = static_cast<float *>(out);
        size_t got = e->out_ring_.pop(p, frames);
        for (size_t i = got; i < frames; i++) p[i] = 0;
        if (e->mute_) for (size_t i = 0; i < frames; i++) p[i] = 0;
    }
}

bool Engine::start() {
    if (!codec_ || running_) return false;
    out_ring_.clear(); mic_ring_.clear();
    ma_device_config cfg = ma_device_config_init(use_mic_ ? ma_device_type_duplex : ma_device_type_playback);
    cfg.sampleRate = 16000;               // miniaudio converts to and from what the sound card runs at
    cfg.playback.format = ma_format_f32; cfg.playback.channels = 1;
    cfg.capture.format = ma_format_f32; cfg.capture.channels = 1;
    cfg.dataCallback = callback;
    cfg.pUserData = this;
    device_.reset(new ma_device);
    if (ma_device_init(nullptr, &cfg, device_.get()) != MA_SUCCESS) {
        device_.reset();
        set_error(use_mic_ ? "Audio could not start: no microphone, or no permission to use it." : "Audio could not start: no sound output.");
        return false;
    }
    if (ma_device_start(device_.get()) != MA_SUCCESS) {
        ma_device_uninit(device_.get()); device_.reset();
        set_error("Audio could not start.");
        return false;
    }
    set_error("");
    escher_tx_reset(codec_); escher_rx_reset(codec_);
    {
        std::lock_guard<std::mutex> g(lock_);
        snap_.heard.clear(); snap_.waterfall.clear(); snap_.status = escher_status_t{}; snap_.serial++;
    }
    queue_.clear(); flowing_ = false;
    running_ = true;
    worker_.reset(new platform::Thread([this] { work(); }));
    return true;
}

void Engine::stop() {
    if (!running_) return;
    running_ = false;
    worker_.reset();                      // joins
    if (device_) { ma_device_uninit(device_.get()); device_.reset(); }
    std::lock_guard<std::mutex> g(lock_);
    snap_.status = escher_status_t{};
    snap_.serial++;
}

bool Engine::snapshot(Snapshot &into) {
    std::lock_guard<std::mutex> g(lock_);
    if (into.serial == snap_.serial) return false;
    into = snap_;
    return true;
}

// ------------------------------------------------------------------- work
void Engine::work() {
    while (running_) {
        if (out_ring_.size() > 16000 * 16 / 100) { sleep_ms(4); continue; }    // 160 ms queued ahead of the speaker
        if (!produce()) sleep_ms(use_mic_ ? 4 : 20);
    }
}

bool Engine::produce() {
    const int step = STEP, nsig = SIGNAL_STEP;
    float *speech = speech_.data(), *out = out_.data();
    if (use_mic_) {
        if (mic_ring_.size() < (size_t)step) return false;
        mic_ring_.pop(speech, step);
    } else {
        std::lock_guard<std::mutex> g(lock_);
        if (sample_.size() < (size_t)step) return false;
        for (int i = 0; i < step; i++) { speech[i] = sample_[sample_pos_]; sample_pos_ = (sample_pos_ + 1) % sample_.size(); }
    }
    Controls p = controls();
    int bad = -1;                         // -1: the callsign did not change
    if (!id_known_ || p.call != id_call_ || p.grid != id_grid_) {
        bad = escher_tx_set_id(codec_, trim(p.call).c_str(), trim(p.grid).c_str()) != 0;
        id_call_ = p.call; id_grid_ = p.grid; id_known_ = true;
    }
    // The ISS straight overhead, 420 km up at 7.4 km/s, heard on 437.8 MHz: the middle 130 s, over and over.
    pass_time_ = p.pass ? std::fmod(pass_time_ + (double)nsig / 24000, 130.0) : 0;
    double along = 7400 * (pass_time_ - 65);
    double slide = p.pass ? -437.8e6 / 2.998e8 * 7400 * along / std::sqrt(420e3 * 420e3 + along * along) : 0;
    radiosim_set_t set{};
    set.cn0_db = (float)p.cn0; set.tuning_hz = (float)(p.tuning + slide); set.fade_hz = FADING_HZ[p.fading];
    set.hills = p.hills; set.gaps = p.gaps; set.noise = p.noise;

    int n = escher_tx(codec_, speech, step, dev_.data());
    escher_fm(dev_.data(), n, &phase_, iq_.data());
    radiosim_run(link_, &set, iq_.data(), n);
    int k;
    if (p.speaker) { fmradio_rx(radio_, iq_.data(), n, audible_.data()); k = escher_rx_audio(codec_, audible_.data(), n, rx_.data()); }
    else k = escher_rx(codec_, iq_.data(), n, rx_.data());
    fmvoice_tx(fm_, speech, step, iq_fm_.data());
    radiosim_run(link_fm_, &set, iq_fm_.data(), nsig);

    // The receiver hands over speech in lumps; play it evenly, one step behind.
    queue_.insert(queue_.end(), rx_.begin(), rx_.begin() + k);
    if (queue_.size() > (size_t)(6 * step)) queue_.erase(queue_.begin(), queue_.end() - 2 * step);
    if (!flowing_ && queue_.size() >= (size_t)(2 * step)) flowing_ = true;
    std::memset(out, 0, sizeof(float) * step);
    if (flowing_) {
        size_t m = std::min((size_t)step, queue_.size());
        std::copy(queue_.begin(), queue_.begin() + (long)m, out);
        queue_.erase(queue_.begin(), queue_.begin() + (long)m);
        if (queue_.empty()) flowing_ = false;
    }
    switch (p.listen) {
    case LISTEN_FM: fmvoice_rx(fm_, iq_fm_.data(), nsig, out, 0); break;
    case LISTEN_ORIGINAL: std::memcpy(out, speech, sizeof(float) * step); break;
    case LISTEN_ON_AIR: fmvoice_rx(monitor_, iq_.data(), n, out, 1); break;
    default: break;
    }
    out_ring_.push(out, step);

    const float *seen = p.listen == LISTEN_FM ? iq_fm_.data() : iq_.data();
    std::memmove(view_.data(), view_.data() + 2 * nsig, sizeof(float) * (view_.size() - 2 * nsig));
    std::memcpy(view_.data() + view_.size() - 2 * nsig, seen, sizeof(float) * 2 * nsig);
    turn_ ^= 1;
    if (turn_ == 1 && bad < 0) return true;                       // the window is redrawn every 120 ms
    radiosim_spectrum(view_.data(), db_.data());
    escher_status_t st;
    escher_rx_status(codec_, &st);
    std::lock_guard<std::mutex> g(lock_);
    snap_.status = st;
    std::string call(st.callsign, strnlen(st.callsign, sizeof st.callsign)), grid(st.grid, strnlen(st.grid, sizeof st.grid));
    snap_.heard = call.empty() ? "" : call + (grid.empty() ? "" : "  " + grid);
    if (bad >= 0) snap_.bad_id = bad != 0;
    snap_.spectrum = db_;
    snap_.waterfall.push_back(db_);
    while (snap_.waterfall.size() > (size_t)ROWS) snap_.waterfall.pop_front();
    snap_.serial++;
    return true;
}

// --------------------------------------------------------------- self-test
int Engine::selftest(double seconds) {
    if (!codec_) { std::fprintf(stderr, "%s\n", error_.c_str()); return 1; }
    if (voices_.empty()) { std::fprintf(stderr, "no voices found next to the program\n"); return 1; }
    {
        std::lock_guard<std::mutex> g(lock_);
        if (sample_.size() < (size_t)STEP) { std::fprintf(stderr, "cannot read %s\n", voices_[(size_t)voice_].path.c_str()); return 1; }
    }
    Controls c = controls();
    std::printf("self-test: %s, %.0f dB-Hz, %+.0f Hz, %s, %s, %.0f s\n", voices_[(size_t)voice_].name.c_str(), c.cn0, c.tuning,
                FADING_LABELS[c.fading], c.speaker ? "from an FM radio's loudspeaker" : "from I/Q", seconds);
    use_mic_ = false;
    escher_tx_reset(codec_); escher_rx_reset(codec_);
    std::vector<float> heard(STEP);
    double energy = 0, at = 0;
    long locked_samples = 0, steps = (long)(seconds * 16000 / STEP);
    int next_report = 1;
    auto t0 = std::chrono::steady_clock::now();
    for (long i = 0; i < steps; i++) {
        produce();
        size_t m = out_ring_.pop(heard.data(), heard.size());
        Snapshot s;
        snapshot(s);
        at = (double)(i + 1) * STEP / 16000;
        if (s.status.sync) {
            locked_samples += (long)m;
            for (size_t j = 0; j < m; j++) energy += (double)heard[j] * heard[j];
        }
        if (at >= next_report) {
            std::printf("%4.1f s: %-9s %5.1f dB-Hz %+6.0f Hz  %s\n", at, s.status.sync ? "locked" : "searching", s.status.cn0_db,
                        s.status.freq_offset, s.heard.c_str());
            next_report++;
        }
    }
    double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    Snapshot s;
    snapshot(s);
    double rms = locked_samples ? std::sqrt(energy / (double)locked_samples) : 0;
    std::string want = trim(c.call) + (trim(c.grid).empty() ? "" : "  " + trim(c.grid));
    for (auto &ch : want) ch = (char)std::toupper((unsigned char)ch);
    bool ok = s.status.sync && s.heard == want && rms > 1e-3;
    std::printf("%.1fx real time (transmitter, two radio links and receiver); speech level %.3f rms; heard \"%s\", sent \"%s\": %s\n",
                at / took, rms, s.heard.c_str(), want.c_str(), ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
