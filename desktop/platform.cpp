// Escher desktop: what differs between Windows, macOS and Linux.
#include "platform.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#include <io.h>
#else
#include <pthread.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

namespace fs = std::filesystem;

namespace platform {

#ifdef _WIN32
static std::wstring wide(const std::string &s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}
static std::string narrow(const std::wstring &w, UINT cp = CP_UTF8) {
    int n = WideCharToMultiByte(cp, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(cp, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
#endif

static fs::path to_path(const std::string &s) { return fs::u8path(s); }
static std::string from_path(const fs::path &p) { return p.u8string(); }

static fs::path exe_dir() {
#ifdef _WIN32
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        DWORD n = GetModuleFileNameW(nullptr, &buf[0], (DWORD)buf.size());
        if (n < buf.size()) { buf.resize(n); break; }
        buf.resize(buf.size() * 2);
    }
    return fs::path(buf).parent_path();
#elif defined(__APPLE__)
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::string buf(size, '\0');
    if (_NSGetExecutablePath(&buf[0], &size) != 0) return fs::current_path();
    std::error_code ec;
    fs::path p = fs::canonical(buf.c_str(), ec);
    return (ec ? fs::path(buf.c_str()) : p).parent_path();
#else
    std::error_code ec;
    fs::path p = fs::read_symlink("/proc/self/exe", ec);
    return ec ? fs::current_path() : p.parent_path();
#endif
}

std::vector<std::string> resource_dirs() {
    std::vector<std::string> out;
    if (const char *e = std::getenv("ESCHER_RESOURCES")) out.push_back(e);
    fs::path d = exe_dir();
#ifdef __APPLE__
    out.push_back(from_path(d.parent_path() / "Resources"));     // Escher.app/Contents/Resources
#endif
    out.push_back(from_path(d));
    out.push_back(from_path(d.parent_path() / "share" / "escher"));  // installed on Linux
    return out;
}

bool exists(const std::string &path) {
    std::error_code ec;
    return fs::exists(to_path(path), ec);
}

std::string find_resource(const std::string &file) {
    for (const auto &d : resource_dirs()) {
        std::string p = from_path(to_path(d) / to_path(file));
        if (exists(p)) return p;
    }
    return "";
}

std::string fopen_path(const std::string &path) {
#ifdef _WIN32
    // The C library opens files in the system code page, which is UTF-8 only
    // when the manifest asks for it (Windows 10 1903 and later). Otherwise the
    // short 8.3 name, which is plain ASCII, gets there too.
    if (GetACP() == CP_UTF8 || std::all_of(path.begin(), path.end(), [](char c) { return (unsigned char)c < 128; })) return path;
    std::wstring w = wide(path), s(MAX_PATH, L'\0');
    DWORD n = GetShortPathNameW(w.c_str(), &s[0], (DWORD)s.size());
    if (n == 0 || n >= s.size()) return path;
    s.resize(n);
    return narrow(s, CP_ACP);
#else
    return path;
#endif
}

std::vector<std::string> list_dir(const std::string &dir, const std::string &extension) {
    std::vector<std::string> out;
    std::error_code ec;
    for (fs::directory_iterator it(to_path(dir), ec), end; !ec && it != end; it.increment(ec)) {
        std::string ext = from_path(it->path().extension());
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        if (it->is_regular_file() && ext == extension) out.push_back(from_path(it->path()));
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::string stem(const std::string &path) { return from_path(to_path(path).stem()); }

std::string config_dir() {
    fs::path d;
#ifdef _WIN32
    if (const wchar_t *a = _wgetenv(L"APPDATA")) d = fs::path(a) / "Escher";
#elif defined(__APPLE__)
    if (const char *h = std::getenv("HOME")) d = fs::path(h) / "Library" / "Application Support" / "Escher";
#else
    if (const char *x = std::getenv("XDG_CONFIG_HOME"); x && *x) d = fs::path(x) / "escher";
    else if (const char *h = std::getenv("HOME")) d = fs::path(h) / ".config" / "escher";
#endif
    if (d.empty()) return "";
    std::error_code ec;
    fs::create_directories(d, ec);
    return ec ? "" : from_path(d);
}

// ------------------------------------------------------------------ thread
static constexpr size_t STACK = 8u << 20;

#ifdef _WIN32
struct Thread::Impl {
    std::function<void()> fn;
    HANDLE h = nullptr;
    static DWORD WINAPI run(LPVOID p) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
        static_cast<Impl *>(p)->fn();
        return 0;
    }
};
Thread::Thread(std::function<void()> fn) : impl_(new Impl) {
    impl_->fn = std::move(fn);
    impl_->h = CreateThread(nullptr, STACK, Impl::run, impl_, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!impl_->h) impl_->fn();           // cannot happen in practice; at least do the work
}
Thread::~Thread() {
    if (impl_->h) { WaitForSingleObject(impl_->h, INFINITE); CloseHandle(impl_->h); }
    delete impl_;
}
#else
struct Thread::Impl {
    std::function<void()> fn;
    pthread_t t{};
    bool started = false;
    static void *run(void *p) {
#ifdef __APPLE__
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#endif
        static_cast<Impl *>(p)->fn();
        return nullptr;
    }
};
Thread::Thread(std::function<void()> fn) : impl_(new Impl) {
    impl_->fn = std::move(fn);
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, STACK);
    impl_->started = pthread_create(&impl_->t, &a, Impl::run, impl_) == 0;
    pthread_attr_destroy(&a);
    if (!impl_->started) impl_->fn();
}
Thread::~Thread() {
    if (impl_->started) pthread_join(impl_->t, nullptr);
    delete impl_;
}
#endif

// ------------------------------------------------------------- file dialog
#ifndef _WIN32
/// Runs a command, gives its first line of output; status 127: not found.
static std::string run(const char *cmd, int *status) {
    std::string out;
    FILE *p = popen(cmd, "r");
    if (!p) { *status = 127; return out; }
    char buf[4096];
    while (fgets(buf, sizeof buf, p)) out += buf;
    int s = pclose(p);
    *status = WIFEXITED(s) ? WEXITSTATUS(s) : 1;
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    size_t nl = out.find('\n');
    if (nl != std::string::npos) out.resize(nl);
    return out;
}
#endif

bool choose_audio_file(void *owner, std::function<void(const std::string &)> done) {
#ifdef _WIN32
    wchar_t file[32768] = L"";
    OPENFILENAMEW o{};
    o.lStructSize = sizeof o;
    o.hwndOwner = (HWND)owner;
    o.lpstrFilter = L"Audio files (*.wav, *.flac, *.mp3)\0*.wav;*.flac;*.mp3\0All files\0*.*\0";
    o.lpstrFile = file;
    o.nMaxFile = sizeof file / sizeof file[0];
    o.lpstrTitle = L"Open a recording";
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
    done(GetOpenFileNameW(&o) ? narrow(file) : std::string());
    return true;
#else
    (void)owner;
#ifdef __APPLE__
    const char *const cmds[] = {
        "osascript -e 'POSIX path of (choose file with prompt \"Open a recording\" of type {\"public.audio\"})' 2>/dev/null"};
#else
    const char *const cmds[] = {
        "zenity --file-selection --title='Open a recording' --file-filter='Audio files | *.wav *.WAV *.flac *.FLAC *.mp3 *.MP3' "
        "--file-filter='All files | *' 2>/dev/null",
        "kdialog --title 'Open a recording' --getopenfilename . 'Audio files (*.wav *.flac *.mp3)' 2>/dev/null",
        "qarma --file-selection --title='Open a recording' 2>/dev/null"};
#endif
    // Is there one at all? Ask the shell, so that a missing one can be reported now.
    std::vector<std::string> have;
    for (const char *c : cmds) {
        std::string tool(c, std::strchr(c, ' ') - c);
        int st = 0;
        run(("command -v " + tool + " >/dev/null 2>&1").c_str(), &st);
        if (st == 0) have.push_back(c);
    }
    if (have.empty()) return false;
    std::thread([cmd = have.front(), done]() {
        int st = 0;
        std::string path = run(cmd.c_str(), &st);
        done(st == 0 ? path : std::string());
    }).detach();
    return true;
#endif
}

void attach_console() {
#ifdef _WIN32
    // Only if nothing receives the output yet: under ctest it goes to a pipe.
    if (_get_osfhandle(_fileno(stdout)) >= 0) return;
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE *f;
        freopen_s(&f, "CONOUT$", "w", stdout);
        freopen_s(&f, "CONOUT$", "w", stderr);
    }
#endif
}

}  // namespace platform
