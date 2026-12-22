// Escher desktop: what differs between Windows, macOS and Linux.
// All strings are UTF-8.
#ifndef ESCHER_DESKTOP_PLATFORM_H_
#define ESCHER_DESKTOP_PLATFORM_H_
#include <functional>
#include <string>
#include <vector>

namespace platform {

/// Folders that may hold escher.bin, the fonts and voices/, most likely first.
std::vector<std::string> ResourceDirs();
/// The first of ResourceDirs() that holds `file`, or "".
std::string FindResourceFile(const std::string& file);
bool Exists(const std::string& path);
/// A path that the C library's fopen() can open (on Windows, also with
/// characters outside the system code page).
std::string FopenPath(const std::string& path);
std::vector<std::string> ListDir(const std::string& dir,
                                 const std::string& extension);
std::string Stem(const std::string& path);
/// The user's settings folder for Escher (created), or "" if there is none.
std::string ConfigDir();

/// A thread with a large stack (the receiver keeps big arrays on it), at the
/// priority for audio work.
class Thread {
 public:
  explicit Thread(std::function<void()> fn);
  ~Thread();  // joins
  Thread(const Thread&) = delete;
  Thread& operator=(const Thread&) = delete;

 private:
  struct Impl;
  Impl* impl_;
};

/// Asks for an audio file. `done` gets the path, or "" if none was chosen,
/// perhaps on another thread. `owner` is the native window (HWND on Windows).
/// Returns false if this system has no way to ask (then `done` is not called).
bool ChooseAudioFile(void* owner, std::function<void(const std::string&)> done);

/// So that a program built as a window program still prints when run from a
/// terminal.
void AttachParentConsole();

}  // namespace platform

#endif  // ESCHER_DESKTOP_PLATFORM_H_
