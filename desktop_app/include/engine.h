// Escher desktop: the audio engine. Speech -> Escher transmitter -> simulated
// radio link -> Escher receiver -> speaker, all in real time. The same as
// desktop_app/macos/src/Engine.swift in the Mac app.
#ifndef ESCHER_DESKTOP_ENGINE_H_
#define ESCHER_DESKTOP_ENGINE_H_
#include <atomic>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "escher.h"
#include "radiosim.h"
#include "ring.h"

enum Listen {
  kListenEscher,
  kListenFm,
  kListenOriginal,
  kListenOnAir,
  kListenCount
};
enum Fading {
  kFadingNone,
  kFadingWalking,
  kFadingCar2m,
  kFadingCar70cm,
  kFadingAircraft,
  kFadingCount
};
enum Noise { kNoisePlain, kNoiseIgnition, kNoisePowerLine, kNoiseCount };
extern const char* const kListenLabels[kListenCount];
extern const char* const kFadingLabels[kFadingCount];
extern const float kFadingHz[kFadingCount];
extern const char* const kNoiseLabels[kNoiseCount];

/// Everything the audio thread needs to know, copied as a whole.
struct Controls {
  double cn0 = 43, tuning = 0;
  int fading = kFadingNone, noise = kNoisePlain, listen = kListenEscher;
  bool hills = false, gaps = false, pass = false;
  bool speaker = false;  // receive from an FM radio's loudspeaker, not from I/Q
  std::string call = "W1AW", grid = "FN31PR";
};

struct Voice {
  std::string name, path;
};

/// What the window shows, made by the audio thread.
struct Snapshot {
  uint64_t serial = 0;  // goes up with every change
  EscherStatus status{};
  std::string heard;
  bool bad_id = false;
  std::vector<float> spectrum;               // dB, SPAN points over 24 kHz
  std::deque<std::vector<float>> waterfall;  // newest last
};

struct ma_device;
namespace platform {
class Thread;
}

class Engine {
 public:
  static constexpr int kStep =
      960;  // speech samples worked on at a time, 60 ms
  static constexpr int kSignalStep =
      kStep * 3 / 2;                 // signal samples in the same time
  static constexpr int kSpan = 512;  // points in the spectrum, 24 kHz wide
  static constexpr int kRows = 100;  // of the waterfall, 12 s

  explicit Engine(const std::string& weights);  // path of escher.bin
  ~Engine();

  bool Ready() const { return codec_ != nullptr; }
  std::string Error() const;
  void SetError(const std::string& e);

  Controls GetControls() const;
  void SetControls(const Controls& c);

  const std::vector<Voice>& Voices() const { return voices_; }
  int CurrentVoice() const { return voice_; }
  void SelectVoice(int i);
  /// Opens a recording (WAV, FLAC or MP3) and plays it. False on failure, with
  /// Error().
  bool Open(const std::string& path);

  bool UseMic() const { return use_mic_; }
  void SetUseMic(bool on);
  void SetMute(bool on) { mute_ = on; }

  bool Running() const { return running_; }
  bool Start();
  void Stop();

  /// Copies the latest status if it changed since `into` was filled. True if it
  /// did.
  bool TakeSnapshot(Snapshot& into);

  /// No window, no sound card: `seconds` of the current voice through the
  /// chain as fast as it goes. Prints what the receiver did; 0 if it locked
  /// and read the callsign.
  int SelfTest(double seconds);

 private:
  bool Produce();  // one step; false if there was no speech to send
  void Work();
  void Play(int i);
  static void Callback(ma_device* d, void* out, const void* in,
                       unsigned frames);

  Escher* codec_ = nullptr;
  RadioSim *link_ = nullptr, *link_fm_ = nullptr;
  FmVoice *fm_ = nullptr, *monitor_ = nullptr;
  FmRadio* radio_ = nullptr;

  mutable std::mutex lock_;  // controls, sample, error, snapshot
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
  std::vector<float> speech_, out_, dev_, iq_, iq_fm_, rx_, db_, audible_,
      queue_, view_;
  bool flowing_ = false, id_known_ = false;
  std::string id_call_, id_grid_;
  double phase_ = 0, pass_time_ = 0;
  int turn_ = 0;
};

#endif  // ESCHER_DESKTOP_ENGINE_H_
