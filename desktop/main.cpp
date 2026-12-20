// Escher desktop app: speech -> Escher -> simulated radio link -> Escher -> speaker,
// next to ordinary FM. Windows, macOS and Linux; Dear ImGui (docking) on GLFW.
//
//   escher-desktop                    the window
//   escher-desktop --selftest [S]     S seconds (10) through the chain, no window or sound
//   escher-desktop --weights FILE     another escher.bin
//
// For automated checks, as in the Mac app: ESCHER_AUTOSTART=1 starts at launch,
// ESCHER_MUTE=1 keeps it silent, ESCHER_CN0, ESCHER_TUNING, ESCHER_FADING (0-4),
// ESCHER_NOISE (0-2), ESCHER_LISTEN (0-3), ESCHER_PASS and ESCHER_SPEAKER set the controls.
#include "engine.h"
#include "platform.h"

#include "imgui.h"
#include "imgui_internal.h"               // DockBuilder, for the first layout
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include <GLFW/glfw3.h>
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F             // OpenGL 1.2; Windows' gl.h stops at 1.1
#endif
#ifdef _WIN32
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

// ------------------------------------------------------------------ colours
static const ImVec4 INK(0.106f, 0.094f, 0.078f, 1), PAPER(0.953f, 0.925f, 0.863f, 1), TEAL(0.169f, 0.439f, 0.471f, 1),
    RED(0.722f, 0.282f, 0.165f, 1), YELLOW(0.867f, 0.651f, 0.227f, 1);
static ImVec4 shade(ImVec4 c, float k) { return ImVec4(c.x * k, c.y * k, c.z * k, c.w); }
static ImVec4 alpha(ImVec4 c, float a) { return ImVec4(c.x, c.y, c.z, a); }
static ImU32 u32(ImVec4 c) { return ImGui::ColorConvertFloat4ToU32(c); }

struct Fonts {
    ImFont *body = nullptr, *title = nullptr, *mono = nullptr, *big = nullptr, *big_mono = nullptr;
};
static Fonts fonts;
static float ui_scale = 1;              // sizes in this file are at 96 dpi; times this

// ----------------------------------------------------------------- controls
static void from_environment(Controls &c, bool &autostart, bool &mute) {
    auto env = [](const char *n) { return std::getenv(n); };
    auto num = [](const char *v, double lo, double hi, double dflt) { char *e; double d = std::strtod(v, &e); return e != v ? std::min(hi, std::max(lo, d)) : dflt; };
    if (const char *v = env("ESCHER_CN0")) c.cn0 = num(v, 0, 100, c.cn0);
    if (const char *v = env("ESCHER_TUNING")) c.tuning = num(v, -12000, 12000, c.tuning);
    if (const char *v = env("ESCHER_FADING")) c.fading = (int)num(v, 0, FADING_COUNT - 1, c.fading);
    if (const char *v = env("ESCHER_NOISE")) c.noise = (int)num(v, 0, NOISE_COUNT - 1, c.noise);
    if (const char *v = env("ESCHER_LISTEN")) c.listen = (int)num(v, 0, LISTEN_COUNT - 1, c.listen);
    if (env("ESCHER_PASS")) c.pass = true;
    if (env("ESCHER_SPEAKER")) c.speaker = true;
    autostart = env("ESCHER_AUTOSTART") != nullptr;
    mute = env("ESCHER_MUTE") != nullptr;
}

// ------------------------------------------------------------------- widgets
static std::string upper(std::string s) {
    for (auto &c : s) c = (char)std::toupper((unsigned char)c);
    return s;
}

/// A panel's heading, in small capitals as in the Mac app.
static void heading(const std::string &t) {
    ImGui::PushFont(fonts.title);
    ImGui::TextUnformatted(upper(t).c_str());
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, 2));
}

/// One choice of several, as a row of joined buttons. True if it changed.
static bool segmented(const char *id, const char *const *labels, int n, int *v, float width = -1) {
    ImGui::PushID(id);
    if (width < 0) width = ImGui::GetContentRegionAvail().x;
    const float gap = 2, w = (width - gap * (float)(n - 1)) / (float)n;
    bool changed = false;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, ImGui::GetStyle().ItemSpacing.y));
    for (int i = 0; i < n; i++) {
        if (i) ImGui::SameLine();
        bool on = *v == i;
        if (on) {
            ImGui::PushStyleColor(ImGuiCol_Button, TEAL);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, TEAL);
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, shade(TEAL, 0.85f));
            ImGui::PushStyleColor(ImGuiCol_Text, PAPER);
        }
        if (ImGui::Button(labels[i], ImVec2(w, 0)) && !on) { *v = i; changed = true; }
        if (on) ImGui::PopStyleColor(4);
    }
    ImGui::PopStyleVar();
    ImGui::PopID();
    return changed;
}

static constexpr float LABEL_W = 64, VALUE_W = 84;

static void label(const char *name) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(name);
    ImGui::SameLine(LABEL_W * ui_scale);
}

/// Name, slider, value: one row of the radio link.
static bool slider_row(const char *name, double *v, double lo, double hi, const char *fmt) {
    const float s = ui_scale;
    label(name);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - VALUE_W * s);
    ImGui::PushID(name);
    bool changed = ImGui::SliderScalar("##v", ImGuiDataType_Double, v, &lo, &hi, "");
    ImGui::PopID();
    ImGui::SameLine();
    char buf[32];
    std::snprintf(buf, sizeof buf, fmt, *v);
    ImGui::PushFont(fonts.mono);
    float w = ImGui::CalcTextSize(buf).x;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - w));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(buf);
    ImGui::PopFont();
    return changed;
}

static void tooltip(const char *t) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", t);
}

// ---------------------------------------------------------------- spectrum
/// The channel as the receiver gets it, 24 kHz wide: now, and the last 12 seconds.
class Spectrum {
public:
    void update(const Snapshot &s) {
        now_ = s.spectrum;
        const int w = Engine::SPAN, h = Engine::ROWS;
        px_.assign((size_t)w * h, map()[0]);
        if (!s.waterfall.empty()) {
            // Dark just under the noise of this moment, bright 35 dB higher.
            std::vector<float> last = s.waterfall.back();
            std::nth_element(last.begin(), last.begin() + w / 2, last.end());
            const float floor = last[w / 2] - 8;
            int r = 0;
            for (auto it = s.waterfall.rbegin(); it != s.waterfall.rend() && r < h; ++it, ++r)
                for (int i = 0; i < std::min(w, (int)it->size()); i++)
                    px_[(size_t)r * w + i] = map()[(int)(std::min(std::max(((*it)[i] - floor) / 35, 0.0f), 1.0f) * 255)];
        }
        dirty_ = true;
    }

    void draw(ImVec2 size) {
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImVec2 o = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##spectrum", ImVec2(std::max(size.x, 1.0f), std::max(size.y, 1.0f)));
        const float W = size.x, top = size.y * 0.42f, gap = 20 * ui_scale;
        auto level = [](float db) { return std::min(std::max((db + 70) / 70, 0.0f), 1.0f); };
        ImGui::PushFont(fonts.mono);
        const ImU32 faint = u32(alpha(INK, 0.15f)), text = u32(alpha(INK, 0.65f));
        for (int db = -60; db <= 0; db += 20) {
            float y = o.y + top * (1 - level((float)db));
            dl->AddLine(ImVec2(o.x, y), ImVec2(o.x + W, y), faint);
            if (db < 0) {
                char b[16];
                std::snprintf(b, sizeof b, "%d dB", db);
                dl->AddText(ImVec2(o.x + 2, y - ImGui::GetFontSize() - 1), text, b);
            }
        }
        if (now_.size() > 1) {
            std::vector<ImVec2> line(now_.size());
            for (size_t i = 0; i < now_.size(); i++)
                line[i] = ImVec2(o.x + (float)i / (float)(now_.size() - 1) * W, o.y + top * (1 - level(now_[i])));
            const ImU32 fill = u32(alpha(TEAL, 0.25f));
            for (size_t i = 0; i + 1 < line.size(); i++)
                dl->AddQuadFilled(line[i], line[i + 1], ImVec2(line[i + 1].x, o.y + top), ImVec2(line[i].x, o.y + top), fill);
            dl->AddPolyline(line.data(), (int)line.size(), u32(TEAL), 0, 1.5f);
        }
        for (int k : {-10, -5, 0, 5, 10}) {
            float x = o.x + ((float)k + 12) / 24 * W;
            dl->AddLine(ImVec2(x, o.y + top), ImVec2(x, o.y + top + 4), u32(INK));
            char b[16];
            if (k) std::snprintf(b, sizeof b, "%+d kHz", k); else std::snprintf(b, sizeof b, "0");
            float tw = ImGui::CalcTextSize(b).x;
            dl->AddText(ImVec2(x - tw / 2, o.y + top + 5), text, b);
        }
        ImGui::PopFont();
        upload();
        if (tex_) dl->AddImage((ImTextureID)(intptr_t)tex_, ImVec2(o.x, o.y + top + gap), ImVec2(o.x + W, o.y + size.y));
    }

    /// While the OpenGL context is still there.
    void release() { if (tex_) glDeleteTextures(1, &tex_); tex_ = 0; }

private:
    static const std::vector<uint32_t> &map() {      // ink -> teal -> yellow -> paper
        static std::vector<uint32_t> m = [] {
            const float stops[4][3] = {{27, 24, 20}, {43, 112, 120}, {221, 166, 58}, {243, 236, 220}};
            std::vector<uint32_t> v(256);
            for (int i = 0; i < 256; i++) {
                float t = (float)i / 255 * 3, f;
                int k = std::min((int)t, 2);
                f = t - (float)k;
                uint32_t c[3];
                for (int j = 0; j < 3; j++) c[j] = (uint32_t)(stops[k][j] + f * (stops[k + 1][j] - stops[k][j]));
                v[(size_t)i] = c[0] | c[1] << 8 | c[2] << 16 | 255u << 24;     // RGBA in memory
            }
            return v;
        }();
        return m;
    }
    void upload() {
        if (!dirty_) return;
        if (!tex_) {
            glGenTextures(1, &tex_);
            glBindTexture(GL_TEXTURE_2D, tex_);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, Engine::SPAN, Engine::ROWS, 0, GL_RGBA, GL_UNSIGNED_BYTE, px_.data());
        } else {
            glBindTexture(GL_TEXTURE_2D, tex_);
            glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, Engine::SPAN, Engine::ROWS, GL_RGBA, GL_UNSIGNED_BYTE, px_.data());
        }
        dirty_ = false;
    }

    std::vector<float> now_;
    std::vector<uint32_t> px_ = std::vector<uint32_t>((size_t)Engine::SPAN * Engine::ROWS, 0xff141820u);
    GLuint tex_ = 0;
    bool dirty_ = true;
};

// ----------------------------------------------------------------- the app
static const char *const W_SPECTRUM = "Spectrum", *const W_RECEIVER = "Escher receiver", *const W_HEARD = "Station heard",
                         *const W_LINK = "Simulated radio link", *const W_LISTEN = "Listen to";

struct App {
    GLFWwindow *window = nullptr;
    Engine *e = nullptr;
    Controls c;
    Snapshot snap;
    Spectrum spectrum;
    char call[16] = "", grid[16] = "";
    bool show[5] = {true, true, true, true, true};
    bool reset_layout = false, about = false;
    float scale = 1;
    std::mutex pending_lock;
    std::vector<std::string> pending;     // files to open, from the dialog or dropped
    bool asking = false;

    void open_later(const std::string &path) {
        std::lock_guard<std::mutex> g(pending_lock);
        if (!path.empty()) pending.push_back(path);
        asking = false;
        glfwPostEmptyEvent();
    }

    void ask_for_file() {
        if (asking) return;
        void *owner = nullptr;
#ifdef _WIN32
        owner = glfwGetWin32Window(window);
#endif
        asking = true;
        if (!platform::choose_audio_file(owner, [this](const std::string &p) { open_later(p); })) {
            asking = false;
            e->set_error("No file dialog on this system (install zenity or kdialog): drag a file onto the window instead.");
        }
    }

    void toggle() {
        if (e->running()) e->stop(); else e->start();
    }

    void push() { e->set_controls(c); }

    // ------------------------------------------------------------- layout
    void layout(ImGuiID dock) {
        // As in the Mac app: the spectrum on the left above the receiver and the
        // station heard; the radio link on the right above the listening controls.
        ImGuiViewport *vp = ImGui::GetMainViewport();
        ImGui::DockBuilderRemoveNode(dock);
        ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dock, vp->WorkSize);
        const float W = vp->WorkSize.x, H = vp->WorkSize.y;
        ImGuiID left, right, spec, bottom, recv, heard, link, listen;
        ImGui::DockBuilderSplitNode(dock, ImGuiDir_Right, std::min(0.6f, 480 * scale / W), &right, &left);
        ImGui::DockBuilderSplitNode(left, ImGuiDir_Down, std::min(0.5f, 140 * scale / H), &bottom, &spec);
        ImGui::DockBuilderSplitNode(bottom, ImGuiDir_Left, 0.5f, &recv, &heard);
        ImGui::DockBuilderSplitNode(right, ImGuiDir_Down, std::min(0.6f, 205 * scale / H), &listen, &link);
        ImGui::DockBuilderDockWindow(W_SPECTRUM, spec);
        ImGui::DockBuilderDockWindow(W_RECEIVER, recv);
        ImGui::DockBuilderDockWindow(W_HEARD, heard);
        ImGui::DockBuilderDockWindow(W_LINK, link);
        ImGui::DockBuilderDockWindow(W_LISTEN, listen);
        ImGui::DockBuilderFinish(dock);
    }

    bool begin(const char *name, int i, ImGuiWindowFlags flags = 0) {
        if (!show[i]) return false;
        if (!ImGui::Begin(name, &show[i], flags | ImGuiWindowFlags_NoCollapse)) { ImGui::End(); return false; }
        return true;
    }

    void menu() {
        if (!ImGui::BeginMainMenuBar()) return;
        if (ImGui::BeginMenu("File")) {
            if (ImGui::MenuItem("Open a recording...", nullptr, false, !e->use_mic())) ask_for_file();
            ImGui::Separator();
            if (ImGui::MenuItem("Quit")) glfwSetWindowShouldClose(window, 1);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("View")) {
            const char *names[5] = {W_SPECTRUM, W_RECEIVER, W_HEARD, W_LINK, W_LISTEN};
            for (int i = 0; i < 5; i++) ImGui::MenuItem(names[i], nullptr, &show[i]);
            ImGui::Separator();
            if (ImGui::MenuItem("Reset layout")) { reset_layout = true; for (bool &s : show) s = true; }
            ImGuiIO &io = ImGui::GetIO();
            bool vp = (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) != 0;
            if (ImGui::MenuItem("Panels may leave the window", nullptr, &vp)) {
                if (vp) io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable; else io.ConfigFlags &= ~ImGuiConfigFlags_ViewportsEnable;
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Help")) {
            if (ImGui::MenuItem("About Escher")) about = true;
            ImGui::EndMenu();
        }
        // Start and stop where they can always be reached.
        const char *state = e->running() ? (snap.status.sync ? "LOCKED" : "SEARCHING") : "STOPPED";
        ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::CalcTextSize(state).x - ImGui::GetStyle().ItemSpacing.x * 2);
        ImGui::PushStyleColor(ImGuiCol_Text, snap.status.sync ? TEAL : RED);
        ImGui::TextUnformatted(state);
        ImGui::PopStyleColor();
        ImGui::EndMainMenuBar();
    }

    void draw() {
        const ImGuiID dock = ImGui::GetID("escher-dock");
        if (reset_layout || !ImGui::DockBuilderGetNode(dock)) layout(dock);
        reset_layout = false;
        menu();
        ImGui::PushStyleColor(ImGuiCol_WindowBg, INK);          // the dark gaps between the panels
        ImGui::DockSpaceOverViewport(dock, ImGui::GetMainViewport(), ImGuiDockNodeFlags_AutoHideTabBar);
        ImGui::PopStyleColor();
        const bool locked = snap.status.sync != 0;

        if (begin(W_SPECTRUM, 0, ImGuiWindowFlags_NoScrollbar)) {
            heading(c.listen == LISTEN_FM ? "Ordinary FM (5 kHz deviation) as received: now, and the last 12 seconds"
                                          : "Escher as received: now, and the last 12 seconds");
            spectrum.draw(ImGui::GetContentRegionAvail());
            ImGui::End();
        }

        if (begin(W_RECEIVER, 1)) {
            heading(W_RECEIVER);
            ImGui::PushFont(fonts.big);
            ImGui::PushStyleColor(ImGuiCol_Text, locked ? TEAL : RED);
            ImGui::TextUnformatted(locked ? "LOCKED" : e->running() ? "SEARCHING" : "STOPPED");
            ImGui::PopStyleColor();
            ImGui::PopFont();
            ImGui::PushFont(fonts.mono);
            if (locked && c.speaker) ImGui::Text("about %.0f dB-Hz", snap.status.cn0_db);
            else if (locked) ImGui::Text("%.0f dB-Hz   %+.0f Hz", snap.status.cn0_db, snap.status.freq_offset);
            else ImGui::TextUnformatted(" ");
            if (locked && snap.status.blanked > 0) ImGui::Text("noise blanker: %.0f%% of the time", std::max(1.0, snap.status.blanked / 10.0));
            ImGui::PopFont();
            ImGui::End();
        }

        if (begin(W_HEARD, 2)) {
            heading(W_HEARD);
            ImGui::PushFont(fonts.big_mono);
            ImGui::TextUnformatted(snap.heard.empty() ? "\xe2\x80\x94" : snap.heard.c_str());   // an em dash
            ImGui::PopFont();
            ImGui::End();
        }

        if (begin(W_LINK, 3)) {
            heading(W_LINK);
            bool ch = false;
            ch |= slider_row("Signal", &c.cn0, 26, 65, "%.0f dB-Hz");
            tooltip("Signal power over the noise in 1 Hz. The same for Escher and for FM.");
            // Received voltage into 50 ohms that gives this strength, with a 5 dB noise figure.
            double uv = std::sqrt(std::pow(10, (c.cn0 - 169 - 30) / 10) * 50) * 1e6;
            ImGui::PushStyleColor(ImGuiCol_Text, alpha(INK, 0.65f));
            ImGui::Text("about %.2f \xc2\xb5V on a receiver with a 5 dB noise figure", uv);
            ImGui::PopStyleColor();
            ch |= slider_row("Tuning", &c.tuning, -8500, 8500, "%+.0f Hz");
            label("Fading");
            ch |= segmented("fading", FADING_LABELS, FADING_COUNT, &c.fading);
            label("Noise");
            ch |= segmented("noise", NOISE_LABELS, NOISE_COUNT, &c.noise);
            label("Receiver");
            static const char *const RX[2] = {"SDR (I/Q)", "FM radio's loudspeaker"};
            int sp = c.speaker;
            if (segmented("receiver", RX, 2, &sp)) { c.speaker = sp != 0; ch = true; }
            tooltip("What Escher's receiver is given: the signal itself, or the sound an ordinary FM radio makes of it. The radio needs a stronger signal.");
            ch |= ImGui::Checkbox("Hills and buildings: the level drifts by 6 dB", &c.hills);
            ch |= ImGui::Checkbox("Dropouts: no signal for 0.2 s every second", &c.gaps);
            ch |= ImGui::Checkbox("Satellite pass: ISS overhead on 437.8 MHz, not retuned", &c.pass);
            tooltip("The frequency slides from 8 kHz high to 8 kHz low in 130 s, then starts again.");
            if (ch) push();
            ImGui::End();
        }

        if (begin(W_LISTEN, 4)) {
            heading(W_LISTEN);
            if (segmented("listen", LISTEN_LABELS, LISTEN_COUNT, &c.listen)) push();
            const float s = ui_scale;
            if (ImGui::Button(e->running() ? "Stop" : "Start", ImVec2(70 * s, 0))) toggle();
            tooltip("Space bar");
            ImGui::SameLine();
            bool mic = e->use_mic();
            if (ImGui::Checkbox("Microphone", &mic)) e->set_use_mic(mic);
            tooltip("Use headphones, or the sound goes round in circles");
            ImGui::SameLine();
            const float fw = 82 * s, gw = 76 * s, sp = ImGui::GetStyle().ItemSpacing.x;
            ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - fw - gw - sp));
            ImGui::SetNextItemWidth(fw);
            const ImGuiInputTextFlags up = ImGuiInputTextFlags_CharsUppercase | ImGuiInputTextFlags_CharsNoBlank;
            if (ImGui::InputTextWithHint("##call", "Call", call, 8, up)) { c.call = call; push(); }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(gw);
            if (ImGui::InputTextWithHint("##grid", "Grid", grid, 7, up)) { c.grid = grid; push(); }

            ImGui::BeginDisabled(mic);
            const auto &voices = e->voices();
            int v = e->voice();
            ImGui::SetNextItemWidth(std::min(ImGui::GetContentRegionAvail().x - 120 * s, 270 * s));
            if (ImGui::BeginCombo("##voice", v >= 0 ? voices[(size_t)v].name.c_str() : "No voice")) {
                for (int i = 0; i < (int)voices.size(); i++)
                    if (ImGui::Selectable(voices[(size_t)i].name.c_str(), i == v)) e->select_voice(i);
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            if (ImGui::Button("Open WAV\xe2\x80\xa6")) ask_for_file();
            tooltip("WAV, FLAC or MP3. A file dropped on the window opens too.");
            ImGui::EndDisabled();
            ImGui::PushTextWrapPos(0);
            ImGui::PushStyleColor(ImGuiCol_Text, RED);
            if (snap.bad_id) ImGui::TextUnformatted("That callsign or grid cannot be sent: nothing is sent beside the voice.");
            std::string err = e->error();
            if (!err.empty()) ImGui::TextUnformatted(err.c_str());
            ImGui::PopStyleColor();
            ImGui::PopTextWrapPos();
            ImGui::End();
        }

        if (about) { ImGui::OpenPopup("About Escher"); about = false; }
        ImGui::SetNextWindowSize(ImVec2(460 * scale, 0));
        if (ImGui::BeginPopupModal("About Escher", nullptr, ImGuiWindowFlags_NoResize)) {
            ImGui::PushTextWrapPos(0);
            ImGui::TextUnformatted("Escher " ESCHER_VERSION ": Envelope-Steady Continuous-pHase Encoded Radio.");
            ImGui::TextUnformatted("Neural digital voice for VHF and UHF, by Pieter Ibelings (N4IP) and Claude.");
            ImGui::Spacing();
            ImGui::TextUnformatted("Your voice or a recording goes through Escher's transmitter, a simulated radio link "
                                   "and Escher's receiver, next to ordinary FM with the same transmitter power and noise.");
            ImGui::PopTextWrapPos();
            ImGui::Spacing();
            if (ImGui::Button("Close", ImVec2(90 * scale, 0))) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }

    void frame() {
        {
            std::vector<std::string> todo;
            { std::lock_guard<std::mutex> g(pending_lock); todo.swap(pending); }
            for (const auto &p : todo) if (!e->use_mic()) e->open(p);
        }
        if (e->snapshot(snap)) spectrum.update(snap);
        ImGuiIO &io = ImGui::GetIO();
        if (!io.WantTextInput && !ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(ImGuiKey_Space, false)) toggle();
        draw();
    }
};

// ------------------------------------------------------------------- style
static void style(float scale) {
    ImGuiStyle &st = ImGui::GetStyle();
    st = ImGuiStyle();
    st.WindowPadding = ImVec2(14, 12);
    st.FramePadding = ImVec2(8, 4);
    st.ItemSpacing = ImVec2(8, 7);
    st.WindowRounding = 0;                // panels outside the window are windows of their own
    st.ChildRounding = 8;
    st.FrameRounding = 6;
    st.GrabRounding = 6;
    st.PopupRounding = 8;
    st.TabRounding = 6;
    st.GrabMinSize = 14;
    st.WindowBorderSize = 0;
    st.PopupBorderSize = 1;
    st.DockingSeparatorSize = 8;          // the dark gaps between the panels
    st.WindowMenuButtonPosition = ImGuiDir_None;
    ImVec4 *c = st.Colors;
    const ImVec4 frame = shade(PAPER, 0.92f), line = alpha(INK, 0.25f);
    c[ImGuiCol_Text] = INK;
    c[ImGuiCol_TextDisabled] = alpha(INK, 0.45f);
    c[ImGuiCol_WindowBg] = PAPER;
    c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = PAPER;
    c[ImGuiCol_Border] = line;
    c[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_FrameBg] = frame;
    c[ImGuiCol_FrameBgHovered] = shade(PAPER, 0.88f);
    c[ImGuiCol_FrameBgActive] = shade(PAPER, 0.84f);
    c[ImGuiCol_TitleBg] = shade(PAPER, 0.82f);
    c[ImGuiCol_TitleBgActive] = shade(PAPER, 0.88f);
    c[ImGuiCol_TitleBgCollapsed] = shade(PAPER, 0.82f);
    c[ImGuiCol_MenuBarBg] = PAPER;
    c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab] = alpha(INK, 0.25f);
    c[ImGuiCol_ScrollbarGrabHovered] = alpha(INK, 0.4f);
    c[ImGuiCol_ScrollbarGrabActive] = alpha(INK, 0.55f);
    c[ImGuiCol_CheckMark] = TEAL;
    c[ImGuiCol_SliderGrab] = TEAL;
    c[ImGuiCol_SliderGrabActive] = shade(TEAL, 0.8f);
    c[ImGuiCol_Button] = shade(PAPER, 0.88f);
    c[ImGuiCol_ButtonHovered] = shade(PAPER, 0.82f);
    c[ImGuiCol_ButtonActive] = alpha(TEAL, 0.6f);
    c[ImGuiCol_Header] = alpha(TEAL, 0.3f);
    c[ImGuiCol_HeaderHovered] = alpha(TEAL, 0.45f);
    c[ImGuiCol_HeaderActive] = alpha(TEAL, 0.6f);
    c[ImGuiCol_Separator] = INK;
    c[ImGuiCol_SeparatorHovered] = shade(TEAL, 0.9f);
    c[ImGuiCol_SeparatorActive] = TEAL;
    c[ImGuiCol_ResizeGrip] = alpha(INK, 0.15f);
    c[ImGuiCol_ResizeGripHovered] = alpha(TEAL, 0.6f);
    c[ImGuiCol_ResizeGripActive] = TEAL;
    c[ImGuiCol_Tab] = shade(PAPER, 0.80f);
    c[ImGuiCol_TabHovered] = PAPER;
    c[ImGuiCol_TabSelected] = PAPER;
    c[ImGuiCol_TabSelectedOverline] = TEAL;
    c[ImGuiCol_TabDimmed] = shade(PAPER, 0.75f);
    c[ImGuiCol_TabDimmedSelected] = shade(PAPER, 0.92f);
    c[ImGuiCol_TabDimmedSelectedOverline] = alpha(TEAL, 0.5f);
    c[ImGuiCol_DockingPreview] = alpha(TEAL, 0.6f);
    c[ImGuiCol_DockingEmptyBg] = INK;
    c[ImGuiCol_PlotLines] = TEAL;
    c[ImGuiCol_PlotHistogram] = YELLOW;
    c[ImGuiCol_TextSelectedBg] = alpha(TEAL, 0.35f);
    c[ImGuiCol_DragDropTarget] = YELLOW;
    c[ImGuiCol_NavCursor] = TEAL;
    c[ImGuiCol_ModalWindowDimBg] = alpha(INK, 0.5f);
    st.ScaleAllSizes(scale);
    ui_scale = scale;                     // for the sizes this file works out itself
}

static void load_fonts(float scale, float density) {
    ImGuiIO &io = ImGui::GetIO();
    io.Fonts->Clear();
    static const ImWchar ranges[] = {0x0020, 0x00FF, 0x2013, 0x2014, 0x2026, 0x2026, 0};
    ImFontConfig cfg;
    cfg.RasterizerDensity = density;
    cfg.OversampleH = 2;
    std::string sans = platform::find_resource("Roboto-Medium.ttf"), mono = platform::find_resource("Cousine-Regular.ttf");
    auto add = [&](const std::string &file, float px) -> ImFont * {
        ImFont *f = file.empty() ? nullptr : io.Fonts->AddFontFromFileTTF(platform::fopen_path(file).c_str(), px * scale, &cfg, ranges);
        if (!f) {
            ImFontConfig d;
            d.SizePixels = px * scale;
            f = io.Fonts->AddFontDefault(&d);
        }
        return f;
    };
    fonts.body = add(sans, 15);
    fonts.title = add(sans, 11);
    fonts.mono = add(mono, 13);
    fonts.big = add(sans, 22);
    fonts.big_mono = add(mono, 22);
    io.FontDefault = fonts.body;
}

#ifdef __APPLE__
static constexpr bool SIZES_IN_POINTS = true;      // window sizes in points; pixels are worked out by the system
#else
static constexpr bool SIZES_IN_POINTS = false;
#endif

int main(int argc, char **argv) {
    std::string weights;
    double selftest = -1;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--weights" && i + 1 < argc) weights = argv[++i];
        else if (a == "--selftest") selftest = i + 1 < argc && std::atof(argv[i + 1]) > 0 ? std::atof(argv[++i]) : 10;
        else if (a == "--help" || a == "-h") {
            platform::attach_console();
            std::printf("usage: %s [--weights escher.bin] [--selftest [seconds]]\n", argv[0]);
            return 0;
        } else if (a.rfind("-psn", 0) == 0) {}                         // given by old macOS Finders
        else { platform::attach_console(); std::fprintf(stderr, "unknown argument %s\n", argv[i]); return 2; }
    }
    if (weights.empty()) if (const char *w = std::getenv("ESCHER_WEIGHTS")) weights = w;
    if (weights.empty()) weights = platform::find_resource("escher.bin");

    Engine engine(weights);
    Controls c;
    bool autostart = false, mute = false;
    from_environment(c, autostart, mute);
    engine.set_controls(c);
    engine.set_mute(mute);

    if (selftest > 0) {
        platform::attach_console();
        int r = engine.selftest(selftest);
        std::fflush(stdout);
        return r;
    }

    glfwSetErrorCallback([](int code, const char *what) { std::fprintf(stderr, "GLFW error %d: %s\n", code, what); });
    if (!glfwInit()) {
        platform::attach_console();
        std::fprintf(stderr, "cannot open a window: no display?\n");
        return 1;
    }
#ifdef __APPLE__
    const char *glsl = "#version 150";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#else
    const char *glsl = "#version 130";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
#endif
    float scale = 1, density = 1;
    if (GLFWmonitor *m = glfwGetPrimaryMonitor()) {
        float sx = 1, sy = 1;
        glfwGetMonitorContentScale(m, &sx, &sy);
        if (SIZES_IN_POINTS) density = std::max(1.0f, sx); else scale = std::max(1.0f, sx);
    }
    glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_FALSE);
    GLFWwindow *window = glfwCreateWindow((int)(1120 * scale), (int)(660 * scale), "Escher", nullptr, nullptr);
    if (!window) {
        platform::attach_console();
        std::fprintf(stderr, "cannot open a window with OpenGL 3\n");
        glfwTerminate();
        return 1;
    }
    glfwSetWindowSizeLimits(window, (int)(1010 * scale), (int)(600 * scale), GLFW_DONT_CARE, GLFW_DONT_CARE);
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    if (!std::getenv("ESCHER_NO_VIEWPORTS")) io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    std::string ini;
    if (std::string d = platform::config_dir(); !d.empty()) ini = d + "/layout.ini";
    io.IniFilename = ini.empty() ? nullptr : ini.c_str();
    style(scale);
    load_fonts(scale, density);
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glsl);

    App app;
    app.window = window;
    app.e = &engine;
    app.c = c;
    app.scale = scale;
    std::snprintf(app.call, sizeof app.call, "%s", c.call.c_str());
    std::snprintf(app.grid, sizeof app.grid, "%s", c.grid.c_str());
    glfwSetWindowUserPointer(window, &app);
    glfwSetDropCallback(window, [](GLFWwindow *w, int n, const char **paths) {
        App *a = static_cast<App *>(glfwGetWindowUserPointer(w));
        if (n > 0) a->open_later(paths[0]);
    });
    if (!engine.ready()) engine.set_error(engine.error() + " Put escher.bin next to the program, or give --weights FILE.");
    if (autostart) engine.start();

    while (!glfwWindowShouldClose(window)) {
        // Busy only while there is something moving to show.
        if (engine.running()) glfwPollEvents(); else glfwWaitEventsTimeout(0.25);
        if (glfwGetWindowAttrib(window, GLFW_ICONIFIED)) { glfwWaitEventsTimeout(0.1); continue; }

        // Moved to a screen of another scale (Windows, Linux): new fonts and sizes.
        if (!SIZES_IN_POINTS) {
            float sx = 1, sy = 1;
            glfwGetWindowContentScale(window, &sx, &sy);
            sx = std::max(1.0f, sx);
            if (std::fabs(sx - scale) > 0.01f) {
                scale = app.scale = sx;
                style(scale);
                load_fonts(scale, density);
                ImGui_ImplOpenGL3_DestroyFontsTexture();
                ImGui_ImplOpenGL3_CreateFontsTexture();
            }
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        app.frame();
        ImGui::Render();
        int w, h;
        glfwGetFramebufferSize(window, &w, &h);
        glViewport(0, 0, w, h);
        glClearColor(INK.x, INK.y, INK.z, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
            GLFWwindow *current = glfwGetCurrentContext();
            ImGui::UpdatePlatformWindows();
            ImGui::RenderPlatformWindowsDefault();
            glfwMakeContextCurrent(current);
        }
        glfwSwapBuffers(window);
    }

    engine.stop();
    app.spectrum.release();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
