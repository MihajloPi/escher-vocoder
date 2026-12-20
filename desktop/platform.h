// Escher desktop: what differs between Windows, macOS and Linux.
// All strings are UTF-8.
#pragma once
#include <functional>
#include <string>
#include <vector>

namespace platform {

/// Folders that may hold escher.bin, the fonts and voices/, most likely first.
std::vector<std::string> resource_dirs();
/// The first of resource_dirs() that holds `file`, or "".
std::string find_resource(const std::string &file);
bool exists(const std::string &path);
/// A path that the C library's fopen() can open (on Windows, also with
/// characters outside the system code page).
std::string fopen_path(const std::string &path);
std::vector<std::string> list_dir(const std::string &dir, const std::string &extension);
std::string stem(const std::string &path);
/// The user's settings folder for Escher (created), or "" if there is none.
std::string config_dir();

/// A thread with a large stack (the receiver keeps big arrays on it), at the
/// priority for audio work.
class Thread {
public:
    explicit Thread(std::function<void()> fn);
    ~Thread();                            // joins
    Thread(const Thread &) = delete;
    Thread &operator=(const Thread &) = delete;

private:
    struct Impl;
    Impl *impl_;
};

/// Asks for an audio file. `done` gets the path, or "" if none was chosen,
/// perhaps on another thread. `owner` is the native window (HWND on Windows).
/// Returns false if this system has no way to ask (then `done` is not called).
bool choose_audio_file(void *owner, std::function<void(const std::string &)> done);

/// So that a program built as a window program still prints when run from a terminal.
void attach_console();

}  // namespace platform
