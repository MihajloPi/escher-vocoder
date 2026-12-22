// Escher desktop: the audio engine. See engine.h.
#include "engine.h"

#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#include "audio.h"
#include "platform.h"

const char* const kListenLabels[kListenCount] = {"Escher", "FM, 5 kHz",
                                                 "Original", "Escher on air"};
const char* const kFadingLabels[kFadingCount] = {
    "Steady", "Walking", "Car, 2 m", "Car, 70 cm", "Aircraft"};
const float kFadingHz[kFadingCount] = {0, 2, 13, 40, 120};
const char* const kNoiseLabels[kNoiseCount] = {"Plain noise", "Ignition",
                                               "Power line"};

static std::string Trim(const std::string& s) {
  size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

static void SleepMs(int ms) {
  std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

Engine::Engine(const std::string& weights) {
  if (weights.empty() ||
      !(codec_ = EscherOpen(platform::FopenPath(weights).c_str()))) {
    error_ = "Cannot load the model weights (escher.bin).";
    return;
  }
  link_ = RadioSimOpen(1);
  link_fm_ = RadioSimOpen(1);  // same seed: the same fading for both
  fm_ = FmVoiceOpen(5000);
  monitor_ = FmVoiceOpen(2500);
  radio_ = FmRadioOpen();

  std::string sample = platform::FindResourceFile("sample.wav");
  if (!sample.empty()) voices_.push_back({"Sample", sample});
  for (const auto& dir : platform::ResourceDirs()) {
    auto clips = platform::ListDir(dir + "/voices", ".wav");
    if (clips.empty()) continue;
    for (const auto& c : clips) {
      std::string name = platform::Stem(c);
      for (auto& ch : name)
        if (ch == '_') ch = ' ';
      voices_.push_back({name, c});
    }
    break;  // the first folder that has voices
  }

  const int nmax = kSignalStep + 720;
  speech_.assign(kStep, 0);
  out_.assign(kStep, 0);
  dev_.assign(nmax, 0);
  iq_.assign(2 * nmax, 0);
  iq_fm_.assign(2 * nmax, 0);
  rx_.assign(ESCHER_RX_MAX_OUT(nmax), 0);
  db_.assign(kSpan, 0);
  audible_.assign(nmax, 0);
  view_.assign(4 * kSignalStep, 0);  // the last 120 ms, for the spectrum

  if (!voices_.empty()) SelectVoice(0);
}

Engine::~Engine() {
  Stop();
  if (codec_) EscherClose(codec_);
  if (link_) RadioSimClose(link_);
  if (link_fm_) RadioSimClose(link_fm_);
  if (fm_) FmVoiceClose(fm_);
  if (monitor_) FmVoiceClose(monitor_);
  if (radio_) FmRadioClose(radio_);
}

std::string Engine::Error() const {
  std::lock_guard<std::mutex> g(lock_);
  return error_;
}
void Engine::SetError(const std::string& e) {
  std::lock_guard<std::mutex> g(lock_);
  error_ = e;
}
Controls Engine::GetControls() const {
  std::lock_guard<std::mutex> g(lock_);
  return shared_;
}
void Engine::SetControls(const Controls& c) {
  std::lock_guard<std::mutex> g(lock_);
  shared_ = c;
}

void Engine::Play(int i) {
  const Voice& v = voices_[(size_t)i];
  auto it = opened_.find(v.path);
  std::vector<float> s = it != opened_.end() ? it->second : LoadAudio(v.path);
  std::lock_guard<std::mutex> g(lock_);
  sample_ = std::move(s);
  sample_pos_ = 0;
}

void Engine::SelectVoice(int i) {
  if (i < 0 || i >= (int)voices_.size()) return;
  voice_ = i;
  Play(i);
}

bool Engine::Open(const std::string& path) {
  std::vector<float> s = LoadAudio(path);
  if (s.size() <= 16000) {
    SetError("That file could not be read, or is shorter than a second.");
    return false;
  }
  SetError("");
  opened_[path] = std::move(s);
  int i = 0;
  while (i < (int)voices_.size() && voices_[(size_t)i].path != path) i++;
  if (i == (int)voices_.size()) voices_.push_back({platform::Stem(path), path});
  SelectVoice(i);
  return true;
}

void Engine::SetUseMic(bool on) {
  if (on == use_mic_) return;
  bool was = running_;
  if (was) Stop();
  use_mic_ = on;
  if (was) Start();
}

// ------------------------------------------------------------------- sound
void Engine::Callback(ma_device* d, void* out, const void* in,
                      unsigned frames) {
  Engine* e = static_cast<Engine*>(d->pUserData);
  if (in) e->mic_ring_.Push(static_cast<const float*>(in), frames);
  if (out) {
    float* p = static_cast<float*>(out);
    size_t got = e->out_ring_.Pop(p, frames);
    for (size_t i = got; i < frames; i++) p[i] = 0;
    if (e->mute_)
      for (size_t i = 0; i < frames; i++) p[i] = 0;
  }
}

bool Engine::Start() {
  if (!codec_ || running_) return false;
  out_ring_.Clear();
  mic_ring_.Clear();
  ma_device_config cfg = ma_device_config_init(
      use_mic_ ? ma_device_type_duplex : ma_device_type_playback);
  cfg.sampleRate =
      16000;  // miniaudio converts to and from what the sound card runs at
  cfg.playback.format = ma_format_f32;
  cfg.playback.channels = 1;
  cfg.capture.format = ma_format_f32;
  cfg.capture.channels = 1;
  cfg.dataCallback = Callback;
  cfg.pUserData = this;
  device_.reset(new ma_device);
  if (ma_device_init(nullptr, &cfg, device_.get()) != MA_SUCCESS) {
    device_.reset();
    SetError(use_mic_ ? "Audio could not start: no microphone, or no "
                        "permission to use it."
                      : "Audio could not start: no sound output.");
    return false;
  }
  if (ma_device_start(device_.get()) != MA_SUCCESS) {
    ma_device_uninit(device_.get());
    device_.reset();
    SetError("Audio could not start.");
    return false;
  }
  SetError("");
  EscherTxReset(codec_);
  EscherRxReset(codec_);
  {
    std::lock_guard<std::mutex> g(lock_);
    snap_.heard.clear();
    snap_.waterfall.clear();
    snap_.status = EscherStatus{};
    snap_.serial++;
  }
  queue_.clear();
  flowing_ = false;
  running_ = true;
  worker_.reset(new platform::Thread([this] { Work(); }));
  return true;
}

void Engine::Stop() {
  if (!running_) return;
  running_ = false;
  worker_.reset();  // joins
  if (device_) {
    ma_device_uninit(device_.get());
    device_.reset();
  }
  std::lock_guard<std::mutex> g(lock_);
  snap_.status = EscherStatus{};
  snap_.serial++;
}

bool Engine::TakeSnapshot(Snapshot& into) {
  std::lock_guard<std::mutex> g(lock_);
  if (into.serial == snap_.serial) return false;
  into = snap_;
  return true;
}

// ------------------------------------------------------------------- work
void Engine::Work() {
  while (running_) {
    if (out_ring_.Size() > 16000 * 16 / 100) {
      SleepMs(4);
      continue;
    }  // 160 ms queued ahead of the speaker
    if (!Produce()) SleepMs(use_mic_ ? 4 : 20);
  }
}

bool Engine::Produce() {
  const int step = kStep, nsig = kSignalStep;
  float *speech = speech_.data(), *out = out_.data();
  if (use_mic_) {
    if (mic_ring_.Size() < (size_t)step) return false;
    mic_ring_.Pop(speech, step);
  } else {
    std::lock_guard<std::mutex> g(lock_);
    if (sample_.size() < (size_t)step) return false;
    for (int i = 0; i < step; i++) {
      speech[i] = sample_[sample_pos_];
      sample_pos_ = (sample_pos_ + 1) % sample_.size();
    }
  }
  Controls p = GetControls();
  int bad = -1;  // -1: the callsign did not change
  if (!id_known_ || p.call != id_call_ || p.grid != id_grid_) {
    bad =
        EscherTxSetId(codec_, Trim(p.call).c_str(), Trim(p.grid).c_str()) != 0;
    id_call_ = p.call;
    id_grid_ = p.grid;
    id_known_ = true;
  }
  // The ISS straight overhead, 420 km up at 7.4 km/s, heard on 437.8 MHz: the
  // middle 130 s, over and over.
  pass_time_ = p.pass ? std::fmod(pass_time_ + (double)nsig / 24000, 130.0) : 0;
  double along = 7400 * (pass_time_ - 65);
  double slide = p.pass ? -437.8e6 / 2.998e8 * 7400 * along /
                              std::sqrt(420e3 * 420e3 + along * along)
                        : 0;
  RadioSimSettings set{};
  set.cn0_db = (float)p.cn0;
  set.tuning_hz = (float)(p.tuning + slide);
  set.fade_hz = kFadingHz[p.fading];
  set.hills = p.hills;
  set.gaps = p.gaps;
  set.noise = p.noise;

  int n = EscherTx(codec_, speech, step, dev_.data());
  EscherFm(dev_.data(), n, &phase_, iq_.data());
  RadioSimRun(link_, &set, iq_.data(), n);
  int k;
  if (p.speaker) {
    FmRadioRx(radio_, iq_.data(), n, audible_.data());
    k = EscherRxAudio(codec_, audible_.data(), n, rx_.data());
  } else
    k = EscherRx(codec_, iq_.data(), n, rx_.data());
  FmVoiceTx(fm_, speech, step, iq_fm_.data());
  RadioSimRun(link_fm_, &set, iq_fm_.data(), nsig);

  // The receiver hands over speech in lumps; play it evenly, one step behind.
  queue_.insert(queue_.end(), rx_.begin(), rx_.begin() + k);
  if (queue_.size() > (size_t)(6 * step))
    queue_.erase(queue_.begin(), queue_.end() - 2 * step);
  if (!flowing_ && queue_.size() >= (size_t)(2 * step)) flowing_ = true;
  std::memset(out, 0, sizeof(float) * step);
  if (flowing_) {
    size_t m = std::min((size_t)step, queue_.size());
    std::copy(queue_.begin(), queue_.begin() + (long)m, out);
    queue_.erase(queue_.begin(), queue_.begin() + (long)m);
    if (queue_.empty()) flowing_ = false;
  }
  switch (p.listen) {
    case kListenFm:
      FmVoiceRx(fm_, iq_fm_.data(), nsig, out, 0);
      break;
    case kListenOriginal:
      std::memcpy(out, speech, sizeof(float) * step);
      break;
    case kListenOnAir:
      FmVoiceRx(monitor_, iq_.data(), n, out, 1);
      break;
    default:
      break;
  }
  out_ring_.Push(out, step);

  const float* seen = p.listen == kListenFm ? iq_fm_.data() : iq_.data();
  std::memmove(view_.data(), view_.data() + 2 * nsig,
               sizeof(float) * (view_.size() - 2 * nsig));
  std::memcpy(view_.data() + view_.size() - 2 * nsig, seen,
              sizeof(float) * 2 * nsig);
  turn_ ^= 1;
  if (turn_ == 1 && bad < 0) return true;  // the window is redrawn every 120 ms
  RadioSimSpectrum(view_.data(), db_.data());
  EscherStatus st;
  EscherRxStatus(codec_, &st);
  std::lock_guard<std::mutex> g(lock_);
  snap_.status = st;
  std::string call(st.callsign, strnlen(st.callsign, sizeof st.callsign)),
      grid(st.grid, strnlen(st.grid, sizeof st.grid));
  snap_.heard = call.empty() ? "" : call + (grid.empty() ? "" : "  " + grid);
  if (bad >= 0) snap_.bad_id = bad != 0;
  snap_.spectrum = db_;
  snap_.waterfall.push_back(db_);
  while (snap_.waterfall.size() > (size_t)kRows) snap_.waterfall.pop_front();
  snap_.serial++;
  return true;
}

// --------------------------------------------------------------- self-test
int Engine::SelfTest(double seconds) {
  if (!codec_) {
    std::fprintf(stderr, "%s\n", error_.c_str());
    return 1;
  }
  if (voices_.empty()) {
    std::fprintf(stderr, "no voices found next to the program\n");
    return 1;
  }
  {
    std::lock_guard<std::mutex> g(lock_);
    if (sample_.size() < (size_t)kStep) {
      std::fprintf(stderr, "cannot read %s\n",
                   voices_[(size_t)voice_].path.c_str());
      return 1;
    }
  }
  Controls c = GetControls();
  std::printf("self-test: %s, %.0f dB-Hz, %+.0f Hz, %s, %s, %.0f s\n",
              voices_[(size_t)voice_].name.c_str(), c.cn0, c.tuning,
              kFadingLabels[c.fading],
              c.speaker ? "from an FM radio's loudspeaker" : "from I/Q",
              seconds);
  use_mic_ = false;
  EscherTxReset(codec_);
  EscherRxReset(codec_);
  std::vector<float> heard(kStep);
  double energy = 0, at = 0;
  long locked_samples = 0, steps = (long)(seconds * 16000 / kStep);
  int next_report = 1;
  auto t0 = std::chrono::steady_clock::now();
  for (long i = 0; i < steps; i++) {
    Produce();
    size_t m = out_ring_.Pop(heard.data(), heard.size());
    Snapshot s;
    TakeSnapshot(s);
    at = (double)(i + 1) * kStep / 16000;
    if (s.status.sync) {
      locked_samples += (long)m;
      for (size_t j = 0; j < m; j++) energy += (double)heard[j] * heard[j];
    }
    if (at >= next_report) {
      std::printf("%4.1f s: %-9s %5.1f dB-Hz %+6.0f Hz  %s\n", at,
                  s.status.sync ? "locked" : "searching", s.status.cn0_db,
                  s.status.freq_offset, s.heard.c_str());
      next_report++;
    }
  }
  double took =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - t0)
          .count();
  Snapshot s;
  TakeSnapshot(s);
  double rms = locked_samples ? std::sqrt(energy / (double)locked_samples) : 0;
  std::string want =
      Trim(c.call) + (Trim(c.grid).empty() ? "" : "  " + Trim(c.grid));
  for (auto& ch : want) ch = (char)std::toupper((unsigned char)ch);
  bool ok = s.status.sync && s.heard == want && rms > 1e-3;
  std::printf(
      "%.1fx real time (transmitter, two radio links and receiver); speech "
      "level %.3f rms; heard \"%s\", sent \"%s\": %s\n",
      at / took, rms, s.heard.c_str(), want.c_str(), ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}
