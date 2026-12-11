// OPNA Studio Cardputer native Win32 host.
// P2 palette, MIDI import, arrangement, segment channel routing, save.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <mmsystem.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "midi_file.h"
#include "local_synth.h"
#include "drum_map.h"
#include "board_link.h"


static const COLORREF BG      = RGB(8, 10, 18);
static const COLORREF PANEL   = RGB(20, 26, 46);
static const COLORREF PANEL2  = RGB(30, 38, 66);
static const COLORREF LINE    = RGB(42, 52, 86);
static const COLORREF TEXT    = RGB(214, 222, 243);
static const COLORREF DIM     = RGB(126, 138, 170);
static const COLORREF DIMMER  = RGB(68, 78, 106);
static const COLORREF GOLD    = RGB(255, 212, 94);
static const COLORREF CYAN    = RGB(99, 217, 255);
static const COLORREF GREEN   = RGB(99, 242, 166);
static const COLORREF RED     = RGB(255, 92, 110);
static const COLORREF ORANGE  = RGB(255, 155, 69);
static const COLORREF PURPLE  = RGB(184, 140, 255);
static const COLORREF WHITE   = RGB(255, 255, 255);

static const COLORREF TARGET_COL[11] = {
    DIMMER, GOLD, ORANGE, RED, PURPLE, CYAN, GREEN,
    RGB(83,199,232), RGB(76,198,216), RGB(91,192,190), RGB(255,107,61)
};
static const char* TARGET_NAME[11] = {
    "OFF","FM1","FM2","FM3","FM4","FM5","FM6","SSG1","SSG2","SSG3","DRM"
};
static const int TOP_H = 58;
static const int TOOL_H = 72;
static const int RULER_H = 28;
static const int HEADER_W = 286;
static const int STREAM_H = 118;
static const int STATUS_H = 22;

enum {
    CMD_OPEN = 100, CMD_SAVE, CMD_SAVEAS, CMD_AUTOMAP, CMD_PLAY,
    CMD_PAUSE, CMD_STOP, CMD_ALLOFF, CMD_DEVICE, CMD_TARGET, CMD_PROGRAM,
    CMD_MUTE, CMD_SOLO, CMD_BPMDOWN, CMD_BPMUP,
    CMD_VIEW = 1400, CMD_ADDTRACK, CMD_DELTRACK, CMD_UNDO, CMD_QUANT,
    CMD_VELDOWN, CMD_VELUP, CMD_TRACKSEL, CMD_OPENPMD,
    CMD_FILE, CMD_EDITMENU, CMD_BOARDMENU,
    CMD_TRACKPICK_BASE = 1500,
    CMD_RANGE_BASE = 1000, CMD_TRACK_BASE = 1100,
    CMD_CTX_MUTE = 1200, CMD_CTX_SOLO, CMD_CTX_SAVEAS,
    CMD_PROGRAM_BASE = 1300,
    CMD_DEV_BASE = 2000
};

static std::wstring mbToWide(const std::string& in, UINT cp) {
    if (in.empty()) return L"";
    int n = MultiByteToWideChar(cp, 0, in.data(), (int)in.size(), nullptr, 0);
    if (n <= 0) {
        std::wstring out;
        for (unsigned char c : in) out.push_back(c < 0x80 ? (wchar_t)c : L'?');
        return out;
    }
    std::wstring out((size_t)n, L'\0');
    MultiByteToWideChar(cp, 0, in.data(), (int)in.size(), &out[0], n);
    return out;
}
static std::wstring sjisToWide(const std::string& s) { return mbToWide(s, 932); }
static std::wstring acpToWide(const std::string& s) { return mbToWide(s, CP_ACP); }

struct Button { RECT r; int id; std::string text; };

struct PlayItem {
    double at;
    int track;
    uint8_t status, d1, d2;
    int target;
    std::string log;
};

struct Host {
    HWND hwnd = nullptr;
    Project project;
    int width = 1320, height = 820;
    double pps = 74.0;
    double rowH = 44.0;
    int scrollX = 0, scrollY = 0;
    int selected = 0;
    uint32_t rangeStart = 0, rangeEnd = 0;
    int rangeTrack = 0;
    bool hasRange = false;
    bool dragging = false;
    bool panning = false;
    POINT dragPt{};
    bool pianoView = false;
    double pianoNoteH = 4.0;
    int editVel = 100;
    bool pianoDrag = false;
    uint32_t pianoStart = 0, pianoEnd = 0;
    int pianoPitch = 60;
    bool previewActive = false;
    int previewPitch = -1;
    int previewCh = -1;
    bool pmdLoaded = false;
    std::string pmdPath, pmdTitle;
    BoardLink board;
    bool boardMode = false;
    std::mutex regLogMutex;
    std::deque<std::string> regLog;
    std::wstring pmdTitleW, pmdPathW;
    int pmdPeak[22]{};
    double pmdAccum = 0.0;
    std::chrono::steady_clock::time_point pmdStart;
    std::vector<Project> undoStack;

    HFONT fSmall = nullptr, fUI = nullptr, fBold = nullptr, fMono = nullptr, fJp = nullptr;
    HDC memDC = nullptr;
    HBITMAP memBmp = nullptr;
    int memW = 0, memH = 0;

    HMIDIOUT midi = nullptr;
    int midiDevice = 0;
    std::vector<std::string> devices;
    LocalSynth localSynth;
    std::string status = "IMPORT A MIDI FILE";

    std::atomic<bool> playing{false};
    std::atomic<bool> paused{false};
    double cursorSec = 0.0;
    double playBaseSec = 0.0;
    std::chrono::steady_clock::time_point playStart;
    std::thread worker;
    std::atomic<uint64_t> generation{0};
    std::mutex midiMutex;
    bool bpmEditing = false;
    std::string bpmText;
    RECT bpmHit{};

    std::mutex logMutex;
    std::deque<std::string> logs;

    std::vector<Button> buttons;
    // layout
    int toolH() const { return pmdLoaded ? 38 : 72; }
    int arrTop() const { return TOP_H + toolH(); }
    int trackTop() const { return arrTop() + RULER_H; }
    int streamTop() const { return height - STREAM_H - STATUS_H; }
    int viewLeft() const { return pianoView ? 84 : HEADER_W; }
    int viewW() const { return std::max(80, width - viewLeft()); }
    int viewH() const { return std::max(40, streamTop() - trackTop()); }
    double duration() const { return project.tracks.empty() ? 1.0 : project.duration(); }
    double currentSec() const {
        if (playing) {
            double v = playBaseSec + std::chrono::duration<double>(
                std::chrono::steady_clock::now() - playStart).count();
            return std::max(0.0, std::min(duration(), v));
        }
        return std::max(0.0, std::min(duration(), cursorSec));
    }
    int totalW() const { return std::max(600, (int)(duration() * pps) + 80); }
    int totalH() const {
        if (pianoView) return std::max(1, (int)(128 * pianoNoteH));
        return std::max(1, (int)(project.tracks.size() * rowH));
    }
    int maxScrollX() const { return std::max(0, totalW() - viewW()); }
    int maxScrollY() const { return std::max(0, totalH() - viewH()); }
    int trackY(int i) const { return trackTop() + (int)(i * rowH) - scrollY; }

    Host() {
        devices = listMidiDevices();
        devices.insert(devices.begin(), "LOCAL OPNA SYNTH");
        midiDevice = 0;
    }

    static std::vector<std::string> listMidiDevices() {
        std::vector<std::string> out;
        UINT n = midiOutGetNumDevs();
        for (UINT i = 0; i < n; ++i) {
            MIDIOUTCAPSA caps{};
            if (midiOutGetDevCapsA(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR)
                out.push_back(caps.szPname);
        }
        return out;
    }

    void createFonts() {
        fSmall = CreateFontA(-11, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             FF_DONTCARE, "Segoe UI");
        fUI = CreateFontA(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          FF_DONTCARE, "Segoe UI");
        fBold = CreateFontA(-15, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            FF_DONTCARE, "Segoe UI");
        fMono = CreateFontA(-13, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            FF_DONTCARE, "Consolas");
        fJp = CreateFontW(-19, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          FF_DONTCARE, L"Yu Gothic UI");
    }

    void destroyFonts() {
        DeleteObject(fSmall); DeleteObject(fUI); DeleteObject(fBold); DeleteObject(fMono); DeleteObject(fJp);
    }

    static void fill(HDC dc, int x, int y, int w, int h, COLORREF c) {
        RECT r{x, y, x + w, y + h};
        HGDIOBJ old = SelectObject(dc, GetStockObject(DC_BRUSH));
        SetDCBrushColor(dc, c);
        FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
        SelectObject(dc, old);
    }
    static void rect(HDC dc, int x, int y, int w, int h, COLORREF c, int thick = 1) {
        HGDIOBJ oldp = SelectObject(dc, GetStockObject(DC_PEN));
        HGDIOBJ oldb = SelectObject(dc, GetStockObject(NULL_BRUSH));
        SetDCPenColor(dc, c);
        HPEN p = CreatePen(PS_SOLID, thick, c);
        HGDIOBJ oldp2 = SelectObject(dc, p);
        Rectangle(dc, x, y, x + w, y + h);
        SelectObject(dc, oldp2); DeleteObject(p);
        SelectObject(dc, oldb); SelectObject(dc, oldp);
    }
    void text(HDC dc, int x, int y, const std::string& s, COLORREF c, HFONT f) {
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, c);
        HGDIOBJ old = SelectObject(dc, f);
        TextOutA(dc, x, y, s.c_str(), (int)s.size());
        SelectObject(dc, old);
    }
    void textR(HDC dc, int xr, int y, const std::string& s, COLORREF c, HFONT f) {
        SIZE sz{};
        HGDIOBJ old = SelectObject(dc, f);
        GetTextExtentPoint32A(dc, s.c_str(), (int)s.size(), &sz);
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, c);
        TextOutA(dc, xr - sz.cx, y, s.c_str(), (int)s.size());
        SelectObject(dc, old);
    }
    void textW(HDC dc, int x, int y, const std::wstring& s, COLORREF c, HFONT f) {
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, c);
        HGDIOBJ old = SelectObject(dc, f);
        TextOutW(dc, x, y, s.c_str(), (int)s.size());
        SelectObject(dc, old);
    }
    void button(HDC dc, RECT r, const std::string& label, bool active = false) {
        fill(dc, r.left, r.top, r.right - r.left, r.bottom - r.top, active ? PANEL2 : PANEL);
        rect(dc, r.left, r.top, r.right - r.left - 1, r.bottom - r.top - 1,
             active ? GOLD : LINE);
        SIZE sz{};
        HGDIOBJ old = SelectObject(dc, fSmall);
        GetTextExtentPoint32A(dc, label.c_str(), (int)label.size(), &sz);
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, active ? WHITE : TEXT);
        TextOutA(dc, r.left + (r.right - r.left - sz.cx) / 2,
                 r.top + (r.bottom - r.top - sz.cy) / 2, label.c_str(), (int)label.size());
        SelectObject(dc, old);
    }

    std::string noteName(int n) {
        const char* nn[12] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
        char b[16];
        std::snprintf(b, sizeof(b), "%s%d", nn[((n % 12) + 12) % 12], n / 12 - 1);
        return b;
    }

    bool openMidi() {
        if (midiDevice == 0) {
            if (localSynth.running()) return true;
            if (!localSynth.start()) { status = "LOCAL AUDIO OPEN FAILED"; return false; }
            return true;
        }
        if (midi) return true;
        if (devices.empty()) devices = listMidiDevices();
        int dev = midiDevice - 1;
        if (dev < 0 || dev >= (int)devices.size() - 1) dev = 0;
        if (midiOutOpen(&midi, (UINT)dev, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
            midi = nullptr; status = "MIDI OPEN FAILED"; return false;
        }
        return true;
    }

    void sendMsg(BYTE status, BYTE d1, BYTE d2) {
        if (midiDevice == 0) {
            if (!localSynth.running() && !openMidi()) return;
            localSynth.push(status, d1, d2);
            return;
        }
        std::lock_guard<std::mutex> lk(midiMutex);
        if (!openMidi()) return;
        DWORD msg = (DWORD)status | ((DWORD)d1 << 8) | ((DWORD)d2 << 16);
        midiOutShortMsg(midi, msg);
    }

    void log(const std::string& s) {
        std::lock_guard<std::mutex> lk(logMutex);
        logs.push_back(s);
        while (logs.size() > 200) logs.pop_front();
    }

    void updateScroll() {
        scrollX = std::max(0, std::min(scrollX, maxScrollX()));
        scrollY = std::max(0, std::min(scrollY, maxScrollY()));
        SCROLLINFO si{};
        si.cbSize = sizeof(si);
        si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
        si.nMin = 0; si.nMax = std::max(0, totalW() - 1); si.nPage = viewW(); si.nPos = scrollX;
        SetScrollInfo(hwnd, SB_HORZ, &si, TRUE);
        si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
        si.nMin = 0; si.nMax = std::max(0, totalH() - 1); si.nPage = viewH(); si.nPos = scrollY;
        SetScrollInfo(hwnd, SB_VERT, &si, TRUE);
    }

    uint32_t tickAtX(int mx) const {
        double sec = (mx - viewLeft() + scrollX - 8) / pps;
        if (sec < 0) sec = 0;
        return project.tickAt(sec);
    }
    int xAtTick(uint32_t tick) const {
        return viewLeft() + 8 + (int)(project.secondsAt(tick) * pps) - scrollX;
    }

    void invalidate() { InvalidateRect(hwnd, nullptr, FALSE); }

    void draw(HDC dc) {
        buttons.clear();
        fill(dc, 0, 0, width, height, BG);
        drawTop(dc);
        drawToolbar(dc);
        drawArrangement(dc);
        drawStream(dc);
    }

    double pmdSec() const {
        if (!pmdLoaded) return 0.0;
        if (playing) return pmdAccum + std::chrono::duration<double>(
            std::chrono::steady_clock::now() - pmdStart).count();
        return pmdAccum;
    }

    void drawTop(HDC dc) {
        fill(dc, 0, 0, width, TOP_H, PANEL);
        text(dc, 14, 12, "OPNA STUDIO", GOLD, fBold);
        text(dc, 150, 16, pmdLoaded ? "// PMD HOST" : "// MIDI HOST", CYAN, fUI);
        text(dc, 270, 18, pmdLoaded ? "PMD" : (pianoView ? "PIANO" : "ARRANGE"), DIM, fSmall);
        text(dc, 380, 15, "TIME", DIM, fSmall);
        double sec = pmdLoaded ? pmdSec() : currentSec();
        if (sec < 0) sec = 0;
        char tb[32], bb[32];
        std::snprintf(tb, sizeof(tb), "%02d:%06.3f", (int)(sec / 60), std::fmod(sec, 60.0));
        text(dc, 420, 8, tb, GOLD, fBold);
        if (bpmEditing) {
            std::string e = "BPM " + bpmText + "_";
            text(dc, 535, 15, e, GOLD, fMono);
        } else {
            std::snprintf(bb, sizeof(bb), "BPM %.0f", project.bpm());
            if (project.tracks.empty()) std::snprintf(bb, sizeof(bb), "BPM --");
            text(dc, 535, 15, bb, CYAN, fMono);
        }
        bpmHit = {525, 9, 625, 47};
        int y = 13, h = 30, x = width - 10;
        struct B { int id; const char* label; int w; };
        B bs[] = {
            {CMD_PLAY, "PLAY", 66}, {CMD_PAUSE, "PAUSE", 72}, {CMD_STOP, "STOP", 66},
            {CMD_ALLOFF, "ALL OFF", 84}, {CMD_FILE, "FILE", 70}
        };
        for (auto& b : bs) {
            x -= b.w;
            RECT r{x, y, x + b.w, y + h};
            button(dc, r, b.label);
            Button bt; bt.r = r; bt.id = b.id; bt.text = b.label; buttons.push_back(bt);
            x -= 6;
        }
        fill(dc, 0, TOP_H - 2, width, 2, GOLD);
    }

    void addRegLog(uint32_t frame, uint8_t addr, uint8_t data) {
        char b[64];
        std::snprintf(b, sizeof(b), "F%08u  A%02X  D%02X",
                      (unsigned)frame, addr, data);
        std::lock_guard<std::mutex> lk(regLogMutex);
        regLog.push_back(b);
        while (regLog.size() > 40) regLog.pop_front();
    }

    void showBoardMenu(POINT pt) {
        HMENU m = CreatePopupMenu();
        AppendMenuA(m, MF_STRING | (!boardMode ? MF_CHECKED : 0), CMD_BOARDMENU, "LOCAL OPNA");
        AppendMenuA(m, MF_SEPARATOR, 0, nullptr);
        for (int i = 1; i <= 32; ++i) {
            char name[16]; std::snprintf(name, sizeof(name), "COM%d", i);
            AppendMenuA(m, MF_STRING | (boardMode && board.portName() == name ? MF_CHECKED : 0),
                        CMD_BOARDMENU + i, name);
        }
        int cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN, pt.x, pt.y, 0, hwnd, nullptr);
        DestroyMenu(m);
        if (cmd == 0) return;
        stopPlay();
        if (cmd == CMD_BOARDMENU) {
            board.close();
            boardMode = false;
            localSynth.setPmdRegSink(nullptr);
            localSynth.setPmdMute(false);
            status = "OUTPUT LOCAL OPNA";
            invalidate();
            return;
        }
        int port = cmd - CMD_BOARDMENU;
        char name[16]; std::snprintf(name, sizeof(name), "COM%d", port);
        if (!board.open(name)) {
            char msg[128]; std::snprintf(msg, sizeof(msg), "Cannot open %s", name);
            MessageBoxA(hwnd, msg, "Board output", MB_ICONERROR);
            boardMode = false;
            localSynth.setPmdRegSink(nullptr);
            localSynth.setPmdMute(false);
            return;
        }
        boardMode = true;
        localSynth.setPmdRegSink([this](uint8_t a, uint8_t d, uint32_t f) {
            if (boardMode) { board.reg(a, d, f); addRegLog(f, a, d); }
        });
        localSynth.setPmdMute(true);
        status = std::string("OUTPUT BOARD ") + name;
        invalidate();
    }

    void showFileMenu(POINT pt) {
        HMENU m = CreatePopupMenu();
        AppendMenuA(m, MF_STRING, CMD_OPEN, "Import MIDI...");
        AppendMenuA(m, MF_STRING, CMD_OPENPMD, "Import PMD...");
        AppendMenuA(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuA(m, MF_STRING, CMD_SAVE, "Save");
        AppendMenuA(m, MF_STRING, CMD_SAVEAS, "Save As...");
        AppendMenuA(m, MF_STRING, CMD_AUTOMAP, "Auto Map");
        int cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN, pt.x, pt.y, 0, hwnd, nullptr);
        DestroyMenu(m);
        switch (cmd) {
        case CMD_OPEN: openFile(); break;
        case CMD_OPENPMD: openPmd(); break;
        case CMD_SAVE: save(); break;
        case CMD_SAVEAS: saveAs(); break;
        case CMD_AUTOMAP: autoMap(); break;
        default: break;
        }
    }

    void showEditMenu(POINT pt) {
        HMENU m = CreatePopupMenu();
        AppendMenuA(m, MF_STRING, CMD_UNDO, "Undo\tCtrl+Z");
        AppendMenuA(m, MF_STRING, CMD_QUANT, "Quantize Track\tQ");
        AppendMenuA(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuA(m, MF_STRING, CMD_ADDTRACK, "Add Track");
        AppendMenuA(m, MF_STRING, CMD_DELTRACK, "Delete Track");
        AppendMenuA(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuA(m, MF_STRING, CMD_VELDOWN, "Velocity -8");
        AppendMenuA(m, MF_STRING, CMD_VELUP, "Velocity +8");
        int cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN, pt.x, pt.y, 0, hwnd, nullptr);
        DestroyMenu(m);
        switch (cmd) {
        case CMD_UNDO: undoEdit(); break;
        case CMD_QUANT: quantizeTrack(); break;
        case CMD_ADDTRACK: addTrack(); break;
        case CMD_DELTRACK: deleteTrack(); break;
        case CMD_VELDOWN: editVel = std::max(1, editVel - 8); invalidate(); break;
        case CMD_VELUP: editVel = std::min(127, editVel + 8); invalidate(); break;
        default: break;
        }
    }

    void drawToolbar(HDC dc) {
        int th = toolH();
        fill(dc, 0, TOP_H, width, th, PANEL);
        if (pmdLoaded) {
            std::string out = boardMode ? ("OUTPUT: " + board.portName()) : "OUTPUT: LOCAL";
            RECT r{10, TOP_H + 5, 220, TOP_H + 31};
            button(dc, r, out);
            buttons.push_back({r, CMD_BOARDMENU, out});
            r = {230, TOP_H + 5, 340, TOP_H + 31};
            button(dc, r, "IMPORT PMD");
            buttons.push_back({r, CMD_OPENPMD, "IMPORT PMD"});
            text(dc, 360, TOP_H + 11,
                 boardMode ? "register stream to board, local audio muted"
                           : "PMD mode: local waveOut, no MIDI device", DIM, fSmall);
            fill(dc, 0, TOP_H + th - 1, width, 1, LINE);
            return;
        }

        int x = 10;
        std::string dev = "MIDI: ";
        if (!devices.empty() && midiDevice >= 0 && midiDevice < (int)devices.size()) dev += devices[midiDevice];
        else dev += "NO DEVICE";
        RECT r{x, TOP_H + 5, x + 250, TOP_H + 31};
        button(dc, r, dev); buttons.push_back({r, CMD_DEVICE, dev}); x += 260;
        fill(dc, x, TOP_H + 8, 1, 20, LINE); x += 10;

        std::string tgt = "TARGET: ";
        if (!project.tracks.empty()) {
            int i = std::max(0, std::min(selected, (int)project.tracks.size() - 1));
            int t = project.tracks[i].target;
            tgt += TARGET_NAME[(t >= 0 && t <= 10) ? t : 0];
        } else tgt += "--";
        r = {x, TOP_H + 5, x + 120, TOP_H + 31};
        button(dc, r, tgt); buttons.push_back({r, CMD_TARGET, tgt}); x += 126;

        std::string prog = "PROG: ";
        if (!project.tracks.empty()) {
            int pi = std::max(0, std::min(selected, (int)project.tracks.size() - 1));
            if (project.tracks[pi].program >= 0) prog += std::to_string(project.tracks[pi].program);
            else prog += "FILE";
        } else prog += "--";
        r = {x, TOP_H + 5, x + 90, TOP_H + 31};
        button(dc, r, prog); buttons.push_back({r, CMD_PROGRAM, prog}); x += 96;

        r = {x, TOP_H + 5, x + 60, TOP_H + 31};
        button(dc, r, "MUTE", !project.tracks.empty() && project.tracks[selected].mute);
        buttons.push_back({r, CMD_MUTE, "MUTE"}); x += 66;
        r = {x, TOP_H + 5, x + 60, TOP_H + 31};
        button(dc, r, "SOLO", !project.tracks.empty() && project.tracks[selected].solo);
        buttons.push_back({r, CMD_SOLO, "SOLO"}); x += 66;

        fill(dc, x, TOP_H + 8, 1, 20, LINE); x += 10;
        r = {x, TOP_H + 5, x + 44, TOP_H + 31};
        button(dc, r, "BPM-"); buttons.push_back({r, CMD_BPMDOWN, "BPM-"}); x += 50;
        r = {x, TOP_H + 5, x + 44, TOP_H + 31};
        button(dc, r, "BPM+"); buttons.push_back({r, CMD_BPMUP, "BPM+"}); x += 50;
        text(dc, x + 8, TOP_H + 13, "click BPM to type 30-300", DIMMER, fSmall);

        int x2 = 10;
        auto put = [&](int id, int w, const std::string& label) {
            RECT rr{x2, TOP_H + 41, x2 + w, TOP_H + 65};
            button(dc, rr, label);
            buttons.push_back({rr, id, label});
            x2 += w + 6;
        };
        put(CMD_VIEW, 112, pianoView ? "VIEW: PIANO" : "VIEW: ARRANGE");
        std::string trk = "TRACK: ";
        if (!project.tracks.empty())
            trk += project.tracks[std::max(0, std::min(selected, (int)project.tracks.size() - 1))].name.substr(0, 12);
        else trk += "--";
        put(CMD_TRACKSEL, 132, trk);
        put(CMD_EDITMENU, 76, "EDIT");
        char vb[32]; std::snprintf(vb, sizeof(vb), "VEL %d", editVel);
        text(dc, x2 + 8, TOP_H + 48, vb, CYAN, fMono);
        fill(dc, 0, TOP_H + th - 1, width, 1, LINE);
    }

    void drawRuler(HDC dc) {
        fill(dc, HEADER_W, arrTop(), viewW(), RULER_H, PANEL);
        fill(dc, 0, arrTop(), HEADER_W, RULER_H, PANEL2);
        text(dc, 12, arrTop() + 7, "TRACKS", GOLD, fBold);
        if (project.tracks.empty()) return;
        uint32_t bar = (uint32_t)project.tpb * 4;
        uint32_t end = project.maxTick();
        for (uint32_t tick = 0; tick <= end; tick += bar) {
            int x = xAtTick(tick);
            if (x < HEADER_W - 40 || x > width + 40) continue;
            fill(dc, x, arrTop(), 1, RULER_H, LINE);
            char b[16]; std::snprintf(b, sizeof(b), "%u", tick / bar + 1);
            text(dc, x + 3, arrTop() + 5, b, DIM, fSmall);
        }
    }

    int pitchY(int pitch) const {
        return trackTop() + (int)((127 - pitch) * pianoNoteH) - scrollY;
    }
    int pitchAtY(int y) const {
        int p = 127 - (int)((y - trackTop() + scrollY) / pianoNoteH);
        return std::max(0, std::min(127, p));
    }

    void previewOff() {
        if (previewActive && previewCh >= 0 && previewPitch >= 0) {
            sendMsg((BYTE)(0x80 | previewCh), (BYTE)previewPitch, 0);
        }
        previewActive = false;
        previewPitch = -1;
        previewCh = -1;
        invalidate();
    }

    void previewOn(int pitch) {
        if (project.tracks.empty() || pitch < 0 || pitch > 127) return;
        previewOff();
        Track& t = project.tracks[std::max(0, std::min(selected, (int)project.tracks.size() - 1))];
        int target = t.target > 0 ? t.target : 1;
        int ch = target - 1;
        if (ch < 0 || ch > 15) return;
        if (t.program >= 0) sendMsg((BYTE)(0xc0 | ch), (BYTE)t.program, 0);
        sendMsg((BYTE)(0x90 | ch), (BYTE)pitch, (BYTE)std::max(1, std::min(127, editVel)));
        previewActive = true;
        previewPitch = pitch;
        previewCh = ch;
        invalidate();
    }

    void drawPiano(HDC dc) {
        int top = arrTop(), tt = trackTop(), bottom = streamTop();
        bool drm = !project.tracks.empty() &&
                   project.tracks[std::max(0, std::min(selected, (int)project.tracks.size() - 1))].target == 10;
        static const COLORREF drumCol[6] = {GOLD, ORANGE, CYAN, GREEN, PURPLE, RED};
        auto dark = [](COLORREF c, int pct) {
            return RGB(GetRValue(c) * pct / 100, GetGValue(c) * pct / 100, GetBValue(c) * pct / 100);
        };
        fill(dc, 0, top, width, bottom - top, BG);
        fill(dc, 0, top, 84, RULER_H, PANEL2);
        text(dc, 8, top + 7, "PIANO", GOLD, fBold);
        fill(dc, 84, top, viewW(), RULER_H, PANEL);
        if (!project.tracks.empty()) {
            uint32_t bar = (uint32_t)project.tpb * 4;
            uint32_t end = project.maxTick();
            for (uint32_t tick = 0; tick <= end; tick += bar) {
                int x = xAtTick(tick);
                if (x < 84 || x > width) continue;
                fill(dc, x, top, 1, RULER_H, LINE);
                char b[16]; std::snprintf(b, sizeof(b), "%u", tick / bar + 1);
                text(dc, x + 3, top + 5, b, DIM, fSmall);
            }
        }
        // keys
        fill(dc, 0, tt, 84, bottom - tt, PANEL);
        for (int p = 127; p >= 0; --p) {
            int y = pitchY(p);
            if (y + pianoNoteH < tt || y > bottom) continue;
            bool black = (p % 12 == 1 || p % 12 == 3 || p % 12 == 6 || p % 12 == 8 || p % 12 == 10);
            int dv = drm ? drumVoiceForNote(p) : -1;
            COLORREF keyCol = (previewActive && previewPitch == p)
                ? GOLD : (drm ? (dv >= 0 ? dark(drumCol[dv], 72) : RGB(18, 20, 28))
                              : (black ? PANEL2 : RGB(28, 35, 55)));
            fill(dc, 4, y, 80, (int)pianoNoteH, keyCol);
            fill(dc, 0, y + (int)pianoNoteH - 1, 84, 1, LINE);
            if (!drm && p % 12 == 0) {
                char b[8]; std::snprintf(b, sizeof(b), "C%d", p / 12 - 1);
                text(dc, 8, y, b, black ? WHITE : DIM, fSmall);
            }
        }
        // Available drum rows are highlighted when the track targets DRM.
        if (drm) {
            for (int p = 0; p <= 127; ++p) {
                int y = pitchY(p);
                if (y + pianoNoteH < tt || y > bottom) continue;
                int dv = drumVoiceForNote(p);
                if (dv >= 0)
                    fill(dc, 84, y, width - 84, (int)pianoNoteH, dark(drumCol[dv], 22));
            }
        }
        // grid
        uint32_t step = std::max(1u, (uint32_t)(project.tpb / 4));
        uint32_t end = project.maxTick();
        for (uint32_t tick = 0; tick <= end; tick += step) {
            int x = xAtTick(tick);
            if (x < 84 || x > width) continue;
            fill(dc, x, tt, 1, bottom - tt, ((tick / step) % 4) ? RGB(18, 24, 40) : LINE);
        }
        for (int p = 0; p <= 127; ++p) {
            int y = pitchY(p);
            if (y < tt || y > bottom) continue;
            fill(dc, 84, y + (int)pianoNoteH - 1, width - 84, 1, RGB(20, 26, 44));
        }
        if (!project.tracks.empty()) {
            Track& t = project.tracks[std::max(0, std::min(selected, (int)project.tracks.size() - 1))];
            COLORREF col = TARGET_COL[(t.target >= 0 && t.target <= 10) ? t.target : 0];
            for (auto& c : t.clips) {
                for (auto& n : c.notes) {
                    int x1 = xAtTick(n.start), x2 = xAtTick(n.end);
                    int y = pitchY(n.note);
                    if (x2 < 84 || x1 > width || y + pianoNoteH < tt || y > bottom) continue;
                    int left = std::max(x1, 84), right = std::min(x2, width);
                    if (right <= left) continue;
                    fill(dc, left, y + 1, right - left, std::max(2, (int)pianoNoteH - 2), col);
                    rect(dc, left, y + 1, right - left - 1, std::max(2, (int)pianoNoteH - 2), TEXT);
                }
            }
            if (pianoDrag) {
                uint32_t a = std::min(pianoStart, pianoEnd), b = std::max(pianoStart, pianoEnd);
                int x1 = xAtTick(a), x2 = xAtTick(b), y = pitchY(pianoPitch);
                fill(dc, x1, y + 1, std::max(2, x2 - x1), std::max(2, (int)pianoNoteH - 2), GREEN);
            }
        }
        double sec = currentSec();
        int px = viewLeft() + 8 + (int)(sec * pps) - scrollX;
        if (px >= 84 && px <= width) fill(dc, px, top, 1, bottom - top, RED);
        fill(dc, 0, bottom - 1, width, 1, LINE);
        if (drm) {
            text(dc, 92, bottom - 32,
                 "DRM MAP  BD35/36  SD38-40  TOP49-53/55/57/59/80-81  HH42/44/46/54/69-70/73-74",
                 DIMMER, fSmall);
            text(dc, 92, bottom - 18,
                 "TOM41/43/45/47/48/50/60-66/78-79  RIM37/56/58/67-68/71-72/75-77",
                 DIMMER, fSmall);
        } else {
            text(dc, 92, bottom - 18,
                 "PIANO ROLL  click: add  drag: length  right-click: delete",
                 DIMMER, fSmall);
        }
    }

    void drawPmd(HDC dc) {
        int top = arrTop(), bottom = streamTop();
        fill(dc, 0, top, width, bottom - top, BG);
        fill(dc, 0, top, width, RULER_H, PANEL2);
        text(dc, 12, top + 7, "PMD PLAYBACK", GOLD, fBold);
        text(dc, 132, top + 8, "LOCAL OPNA / PMD DRIVER", CYAN, fSmall);
        text(dc, width - 220, top + 8, "22-CHANNEL SPECTRUM", DIMMER, fSmall);

        const int n = 22;
        static const char* const names[n] = {
            "FM1","FM2","FM3","FM4","FM5","FM6",
            "SSG1","SSG2","SSG3","ADP","RHY",
            "F3B","F3C","S3T","S3N",
            "BD","SD","TP","HH","TM","RM","AX"
        };
        static const COLORREF cols[n] = {
            GOLD, GOLD, GOLD, GOLD, GOLD, GOLD,
            CYAN, CYAN, CYAN, PURPLE, ORANGE,
            GOLD, GOLD, CYAN, CYAN,
            ORANGE, ORANGE, CYAN, GREEN, PURPLE, RED, DIMMER
        };
        uint8_t lv[n];
        localSynth.pmdLevels(lv);

        int sx = 24, sy = top + 38;
        int sw = width - 48 - 380, sh = 190;
        int lx = sx + sw + 16, lw = width - lx - 24;
        fill(dc, sx, sy, sw, sh, PANEL);
        rect(dc, sx, sy, sw, sh, LINE);
        int bw = (sw - 2 - (n - 1) * 3) / n;
        for (int i = 0; i < n; ++i) {
            int x = sx + 1 + i * (bw + 3);
            int ph = lv[i] * (sh - 34) / 127;
            int target = std::max(0, std::min(sh - 34, ph));
            pmdPeak[i] = std::max(target, pmdPeak[i] - 2);
            fill(dc, x, sy + 22, bw, sh - 56, RGB(12, 16, 30));
            fill(dc, x, sy + 22 + (sh - 56 - target), bw, target, cols[i]);
            fill(dc, x, sy + 22 + (sh - 56 - pmdPeak[i]), bw, 2, WHITE);
            text(dc, x, sy + sh - 27, names[i], DIM, fSmall);
        }
        // animated scanline over the spectrum
        int scan = (int)((GetTickCount64() / 18) % (sw - 2));
        fill(dc, sx + 1 + scan, sy + 1, 2, sh - 2, RGB(70, 90, 140));

        // outgoing register log
        fill(dc, lx, sy, lw, sh, PANEL);
        rect(dc, lx, sy, lw, sh, LINE);
        text(dc, lx + 8, sy + 6, "REGISTER OUT", CYAN, fBold);
        std::deque<std::string> rl;
        {
            std::lock_guard<std::mutex> lk(regLogMutex);
            rl = regLog;
        }
        int shown = std::min((int)rl.size(), 17);
        for (int i = 0; i < shown; ++i) {
            const std::string& line = rl[rl.size() - 1 - i];
            text(dc, lx + 8, sy + 26 + i * 9, line, i == 0 ? GOLD : DIM, fSmall);
        }
        if (rl.empty()) text(dc, lx + 8, sy + 26,
                              boardMode ? "waiting for PMD registers" : "select OUTPUT: COMx", DIMMER, fSmall);

        int ty = sy + sh + 16;
        if (!pmdTitleW.empty()) textW(dc, 24, ty, pmdTitleW, WHITE, fJp);
        else text(dc, 24, ty + 2, pmdTitle.empty() ? "(untitled PMD)" : pmdTitle, WHITE, fUI);
        if (!pmdPathW.empty()) textW(dc, 24, ty + 27, pmdPathW, DIMMER, fSmall);
        text(dc, 24, ty + 56, "PMD -> OPNA FM / SSG / Rhythm / PCM", CYAN, fSmall);
        text(dc, 24, ty + 76, "PLAY / PAUSE / STOP use the local waveOut output.", DIMMER, fSmall);
        text(dc, 24, bottom - 34, playing ? "PMD PLAYING" : (paused ? "PMD PAUSED" : "PMD STOPPED"),
             playing ? GOLD : CYAN, fBold);
        fill(dc, 0, bottom - 2, width, 2, LINE);
    }

    void drawArrangement(HDC dc) {
        if (pmdLoaded) { drawPmd(dc); return; }
        if (pianoView) { drawPiano(dc); return; }
        drawRuler(dc);
        int tt = trackTop();
        int stream = streamTop();
        fill(dc, HEADER_W, tt, viewW(), std::max(1, stream - tt), BG);
        fill(dc, 0, tt, HEADER_W, std::max(1, stream - tt), PANEL);
        if (project.tracks.empty()) {
            text(dc, HEADER_W + 24, tt + 28, "OPEN A MIDI FILE TO BUILD THE ARRANGEMENT", DIM, fUI);
            return;
        }
        for (int i = 0; i < (int)project.tracks.size(); ++i) {
            Track& t = project.tracks[i];
            int y = trackY(i);
            if (y + rowH < tt || y > stream) continue;
            COLORREF col = TARGET_COL[(t.target >= 0 && t.target <= 10) ? t.target : 0];
            fill(dc, 0, y, HEADER_W, (int)rowH, i == selected ? PANEL2 : PANEL);
            fill(dc, 0, y, 4, (int)rowH, col);
            fill(dc, HEADER_W, y, viewW(), (int)rowH, (i & 1) ? RGB(11, 14, 24) : BG);
            fill(dc, 0, y + (int)rowH - 1, width, 1, LINE);
            char b[64];
            std::snprintf(b, sizeof(b), "%02d", t.index);
            text(dc, 10, y + 5, b, DIM, fMono);
            text(dc, 38, y + 3, t.name.substr(0, 28), TEXT, fBold);
            std::string chs;
            for (int ch : t.channels) { if (!chs.empty()) chs += ","; chs += std::to_string(ch); }
            std::snprintf(b, sizeof(b), "CH %-8s %s", chs.c_str(), TARGET_NAME[(t.target >= 0 && t.target <= 10) ? t.target : 0]);
            text(dc, 38, y + 22, b, CYAN, fSmall);
            RECT mr{HEADER_W - 60, y + 8, HEADER_W - 42, y + 24};
            RECT sr{HEADER_W - 38, y + 8, HEADER_W - 20, y + 24};
            fill(dc, mr.left, mr.top, mr.right - mr.left, mr.bottom - mr.top, t.mute ? RED : PANEL);
            fill(dc, sr.left, sr.top, sr.right - sr.left, sr.bottom - sr.top, t.solo ? GOLD : PANEL);
            rect(dc, mr.left, mr.top, mr.right - mr.left, mr.bottom - mr.top, LINE);
            rect(dc, sr.left, sr.top, sr.right - sr.left, sr.bottom - sr.top, LINE);
            text(dc, mr.left + 8, y + 8, "M", t.mute ? BG : DIM, fSmall);
            text(dc, sr.left + 8, y + 8, "S", t.solo ? BG : DIM, fSmall);
            drawGrid(dc, y);
            for (auto& clip : t.clips) drawClip(dc, t, clip, y);
            if (hasRange && rangeTrack == i) {
                int a = xAtTick(std::min(rangeStart, rangeEnd));
                int bx = xAtTick(std::max(rangeStart, rangeEnd));
                HPEN p = CreatePen(PS_DASH, 1, GOLD);
                HGDIOBJ old = SelectObject(dc, p);
                HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
                Rectangle(dc, a, y + 2, bx, y + (int)rowH - 2);
                SelectObject(dc, ob); SelectObject(dc, old); DeleteObject(p);
            }
            if (i == selected) rect(dc, 0, y, width, (int)rowH, GOLD, 1);
        }
        // playhead
        double sec = currentSec();
        int px = viewLeft() + 8 + (int)(sec * pps) - scrollX;
        if (px >= viewLeft() && px <= width) {
            fill(dc, px, arrTop(), 1, stream - arrTop(), RED);
        }
        fill(dc, 0, stream - 1, width, 1, LINE);
    }

    void drawGrid(HDC dc, int y) {
        uint32_t bar = (uint32_t)project.tpb;
        uint32_t end = project.maxTick();
        for (uint32_t tick = 0; tick <= end; tick += bar) {
            int x = xAtTick(tick);
            if (x < HEADER_W || x > width) continue;
            fill(dc, x, y, 1, (int)rowH, ((tick / bar) % 4) ? RGB(20, 26, 44) : LINE);
        }
    }

    void drawClip(HDC dc, Track& t, const Clip& clip, int y) {
        std::vector<uint32_t> cuts{clip.start, clip.end};
        for (auto& o : t.overrides) {
            if (o.start > clip.start && o.start < clip.end) cuts.push_back(o.start);
            if (o.end > clip.start && o.end < clip.end) cuts.push_back(o.end);
        }
        std::sort(cuts.begin(), cuts.end());
        cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
        for (size_t ci = 0; ci + 1 < cuts.size(); ++ci) {
            uint32_t a = cuts[ci], b = cuts[ci + 1];
            if (b <= a) continue;
            int target = project.targetAt(t, a + (b - a) / 2);
            COLORREF col = TARGET_COL[(target >= 0 && target <= 10) ? target : 0];
            int x1 = xAtTick(a), x2 = xAtTick(b);
            if (x2 < HEADER_W || x1 > width) continue;
            int left = std::max(x1, HEADER_W), right = std::min(x2, width);
            if (right <= left) continue;
            fill(dc, left, y + 6, right - left, (int)rowH - 12, col);
            rect(dc, left, y + 6, right - left - 1, (int)rowH - 12, TEXT);
            // notes
            int lo = 127, hi = 0;
            for (auto& n : clip.notes) { lo = std::min(lo, (int)n.note); hi = std::max(hi, (int)n.note); }
            int span = std::max(1, hi - lo);
            for (auto& n : clip.notes) {
                if (n.end <= a || n.start >= b) continue;
                int nx1 = xAtTick(std::max(n.start, a));
                int nx2 = std::max(nx1 + 1, xAtTick(std::min(n.end, b)));
                int ny = y + (int)rowH - 9 - (int)((n.note - lo) * (rowH - 18) / span);
                fill(dc, std::max(nx1, left), ny, std::max(1, std::min(nx2, right) - std::max(nx1, left)), 1, TEXT);
            }
            text(dc, left + 4, y + 7, TARGET_NAME[(target >= 0 && target <= 10) ? target : 0], BG, fSmall);
        }
    }

    void drawStream(HDC dc) {
        int top = streamTop();
        fill(dc, 0, top, width, STREAM_H, BG);
        fill(dc, 0, top + 3, width, 1, LINE);
        text(dc, 12, top + 9, "PLAYBACK STREAM", GOLD, fBold);
        std::deque<std::string> copy;
        {
            std::lock_guard<std::mutex> lk(logMutex);
            copy = logs;
        }
        int n = (int)copy.size();
        int first = n > 5 ? n - 5 : 0;
        for (int i = first; i < n; ++i)
            text(dc, 12, top + 30 + (i - first) * 15, copy[i], TEXT, fMono);
        fill(dc, 0, height - STATUS_H, width, STATUS_H, PANEL);
        text(dc, 12, height - STATUS_H + 4, status, CYAN, fSmall);
        std::string mode = playing ? "PLAYING" : (paused ? "PAUSED" : "STOPPED");
        textR(dc, width - 12, height - STATUS_H + 4, mode,
              playing ? GREEN : (paused ? GOLD : DIM), fSmall);
    }

    void ensureBuffer() {
        HDC screen = GetDC(hwnd);
        if (!memDC) memDC = CreateCompatibleDC(screen);
        if (!memBmp || memW != width || memH != height) {
            if (memBmp) DeleteObject(memBmp);
            memBmp = CreateCompatibleBitmap(screen, std::max(1, width), std::max(1, height));
            memW = width; memH = height;
            SelectObject(memDC, memBmp);
        }
        ReleaseDC(hwnd, screen);
    }

    void paint() {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        ensureBuffer();
        draw(memDC);
        BitBlt(dc, 0, 0, width, height, memDC, 0, 0, SRCCOPY);
        EndPaint(hwnd, &ps);
    }

    void openPmd() {
        char file[MAX_PATH] = {};
        OPENFILENAMEA ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwnd;
        ofn.lpstrFilter = "PMD music (*.M;*.PMD)\0*.M;*.m;*.PMD;*.pmd\0All Files\0*.*\0";
        ofn.lpstrFile = file; ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
        if (!GetOpenFileNameA(&ofn)) return;
        stopPlay();
        std::string err;
        if (!localSynth.loadPmd(file, err)) {
            MessageBoxA(hwnd, err.c_str(), "PMD import failed", MB_ICONERROR);
            return;
        }
        pmdLoaded = true;
        pmdPath = file;
        pmdTitle = localSynth.pmdTitle();
        pmdTitleW = sjisToWide(pmdTitle);
        pmdPathW = acpToWide(pmdPath);
        pmdAccum = 0.0;
        status = "PMD LOADED";
        updateScroll(); invalidate();
    }

    void openFile() {
        char file[MAX_PATH] = {};
        OPENFILENAMEA ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwnd;
        ofn.lpstrFilter = "MIDI Files\0*.mid;*.midi;*.MID;*.MIDI\0All Files\0*.*\0";
        ofn.lpstrFile = file; ofn.nMaxFile = MAX_PATH;
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
        if (!GetOpenFileNameA(&ofn)) return;
        if (pmdLoaded) { stopPlay(); localSynth.unloadPmd(); pmdLoaded = false; pmdTitle.clear(); pmdPath.clear(); }
        std::string err;
        if (!project.load(file, err)) {
            MessageBoxA(hwnd, err.c_str(), "MIDI import failed", MB_ICONERROR);
            return;
        }
        if (pmdLoaded) { localSynth.unloadPmd(); pmdLoaded = false; pmdTitle.clear(); }
        selected = 0; hasRange = false; dragging = false;
        scrollX = scrollY = 0; pps = 74.0; rowH = 44.0;
        status = std::string("IMPORTED ") + file;
        updateScroll(); invalidate();
    }

    void saveAs() {
        if (project.tracks.empty()) return;
        char file[MAX_PATH] = {};
        OPENFILENAMEA ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwnd;
        ofn.lpstrFilter = "MIDI Files\0*.mid\0All Files\0*.*\0";
        ofn.lpstrFile = file; ofn.nMaxFile = MAX_PATH;
        ofn.lpstrDefExt = "mid";
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
        if (!GetSaveFileNameA(&ofn)) return;
        saveTo(file);
    }

    void saveTo(const std::string& path) {
        std::string err;
        if (!project.save(path, err)) {
            MessageBoxA(hwnd, err.c_str(), "Save failed", MB_ICONERROR);
            return;
        }
        project.path = path;
        status = "SAVED " + path;
        invalidate();
    }

    void save() {
        if (project.tracks.empty()) return;
        if (project.path.empty()) saveAs(); else saveTo(project.path);
    }

    void autoMap() {
        if (project.tracks.empty()) return;
        project.autoMap();
        project.buildClips();
        status = "AUTO MAP";
        liveRefresh();
    }

    void setBpm(int bpm) {
        bpm = std::max(30, std::min(300, bpm));
        project.tempos.clear();
        project.tempos.push_back({0, (uint32_t)(60000000.0 / bpm)});
        status = "BPM " + std::to_string(bpm);
        if (playing) { cursorSec = currentSec(); startPlay(); }
        else invalidate();
    }

    std::vector<PlayItem> buildPlay(double baseSec) {
        std::vector<PlayItem> out;
        for (auto& e : project.playbackEvents()) {
            PlayItem p;
            p.at = project.secondsAt(e.tick);
            if (p.at < baseSec - 1e-6) continue;
            p.track = e.track;
            p.status = e.status; p.d1 = e.d1; p.d2 = e.d2;
            p.target = e.target;
            int hi = e.status & 0xf0;
            std::string what;
            if (hi == 0x90 && e.d2) what = "NOTE ON " + noteName(e.d1) + " V" + std::to_string(e.d2);
            else if (hi == 0x80 || (hi == 0x90 && !e.d2)) what = "NOTE OFF " + noteName(e.d1);
            else if (hi == 0xc0) what = "PROGRAM " + std::to_string(e.d1);
            else if (hi == 0xb0) what = "CC" + std::to_string(e.d1) + "=" + std::to_string(e.d2);
            else if (hi == 0xe0) what = "PITCH " + std::to_string((int16_t)((e.d2 << 7) | e.d1));
            char prefix[80];
            std::string tn = (e.track >= 0 && e.track < (int)project.tracks.size()) ? project.tracks[e.track].name : "?";
            std::snprintf(prefix, sizeof(prefix), "%02d %-18s %-4s CH%-2d ",
                          e.track + 1, tn.substr(0, 18).c_str(),
                          TARGET_NAME[(e.target >= 0 && e.target <= 10) ? e.target : 0],
                          (e.status & 0x0f) + 1);
            p.log = std::string(prefix) + what;
            out.push_back(p);
        }
        return out;
    }

    void stopWorker() {
        generation++;
        if (worker.joinable()) worker.detach();
        worker = std::thread();
        playing = false;
    }

    void haltPlayback() {
        stopWorker();
        allOff();
    }

    void resumeActiveNotes(double sec) {
        uint32_t tick = project.tickAt(sec);
        bool solo = false;
        for (auto& x : project.tracks) solo = solo || x.solo;
        for (auto& t : project.tracks) {
            if (t.mute || (solo && !t.solo)) continue;
            if (t.program >= 0) {
                int tgt = project.targetAt(t, tick);
                if (tgt > 0) sendMsg((BYTE)(0xc0 | (tgt - 1)), (BYTE)t.program, 0);
            } else {
                for (auto& e : t.events) {
                    if (e.tick > tick) break;
                    if ((e.status & 0xf0) == 0xc0) {
                        int tgt = project.targetAt(t, e.tick);
                        if (tgt > 0) sendMsg((BYTE)(0xc0 | (tgt - 1)), e.d1, 0);
                    }
                }
            }
            for (auto& c : t.clips) {
                if (tick < c.start || tick >= c.end) continue;
                for (auto& n : c.notes) {
                    if (n.start < tick && n.end > tick && n.note < 128) {
                        int tgt = project.targetAt(t, n.start);
                        if (tgt > 0) sendMsg((BYTE)(0x90 | (tgt - 1)), n.note, 100);
                    }
                }
            }
        }
    }

    void startPlay() {
        if (pmdLoaded) {
            bool resume = paused;
            if (boardMode) {
                if (!board.isOpen()) { status = "BOARD COM CLOSED"; invalidate(); return; }
                if (!resume) board.start();
            }
            bool ok = resume ? localSynth.startPmd() : localSynth.restartPmd();
            if (!ok && boardMode) board.stop();
            if (!ok) { status = "PMD AUDIO OPEN FAILED"; invalidate(); return; }
            playStart = std::chrono::steady_clock::now();
            pmdStart = playStart;
            if (!resume) pmdAccum = 0.0;
            playing = true;
            paused = false;
            status = "PMD PLAYING";
            invalidate();
            return;
        }
        if (project.tracks.empty()) return;
        haltPlayback();
        if (!openMidi()) return;
        double base = std::max(0.0, std::min(duration(), cursorSec));
        auto items = buildPlay(base);
        if (items.empty()) {
            status = "NO MAPPED EVENTS"; paused = false; invalidate(); return;
        }
        { std::lock_guard<std::mutex> lk(logMutex); logs.clear(); }
        cursorSec = base;
        playBaseSec = base;
        paused = false;
        playing = true;
        playStart = std::chrono::steady_clock::now();
        resumeActiveNotes(base);
        uint64_t gen = ++generation;
        worker = std::thread([this, items, base, gen]() {
            size_t i = 0;
            while (i < items.size() && gen == generation.load()) {
                auto target = playStart + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                    std::chrono::duration<double>(items[i].at - base));
                while (gen == generation.load() && std::chrono::steady_clock::now() < target)
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                if (gen != generation.load()) return;
                int ch = items[i].target - 1;
                if (ch >= 0 && ch < 16) {
                    sendMsg((BYTE)((items[i].status & 0xf0) | ch), items[i].d1, items[i].d2);
                    log(items[i].log);
                }
                ++i;
            }
            if (gen == generation.load()) {
                cursorSec = duration();
                paused = false;
                playing = false;
                PostMessageA(hwnd, WM_APP + 2, 0, 0);
            }
        });
        status = "PLAYING";
        invalidate();
    }

    void pausePlay() {
        if (!playing) return;
        if (pmdLoaded) {
            pmdAccum += std::chrono::duration<double>(
                std::chrono::steady_clock::now() - pmdStart).count();
            if (boardMode) board.panic();
            localSynth.pausePmd(true);
            playing = false;
            paused = true;
            status = "PMD PAUSED";
            invalidate();
            return;
        }
        previewOff();
        cursorSec = currentSec();
        stopWorker();
        paused = true;
        allOff();
        status = "PAUSED";
        invalidate();
    }

    void stopPlay() {
        if (pmdLoaded) {
            if (boardMode) board.stop();
            localSynth.stopPmd();
            playing = false;
            paused = false;
            pmdAccum = 0.0;
            status = "PMD STOPPED";
            invalidate();
            return;
        }
        stopWorker();
        cursorSec = 0;
        paused = false;
        allOff();
        status = "STOPPED";
        invalidate();
    }

    void togglePlay() {
        if (playing) pausePlay(); else startPlay();
    }

    void seekTo(double sec, bool restartIfPlaying) {
        cursorSec = std::max(0.0, std::min(duration(), sec));
        if (playing) {
            if (restartIfPlaying) startPlay();
        } else {
            status = paused ? "PAUSED" : "SEEK";
            invalidate();
        }
    }

    void seekRelative(double delta) {
        cursorSec = std::max(0.0, std::min(duration(), currentSec() + delta));
        if (playing) startPlay();
        else { paused = false; status = "SEEK"; invalidate(); }
    }

    void allOff() {
        if (pmdLoaded) { stopPlay(); return; }
        if (midiDevice == 0) {
            if (!localSynth.running()) return;
            for (int ch = 0; ch < 16; ++ch) {
                localSynth.push((BYTE)(0xb0 | ch), 123, 0);
                localSynth.push((BYTE)(0xb0 | ch), 120, 0);
            }
            return;
        }
        if (!midi) return;
        for (int ch = 0; ch < 16; ++ch) {
            sendMsg((BYTE)(0xb0 | ch), 123, 0);
            sendMsg((BYTE)(0xb0 | ch), 120, 0);
        }
    }

    void pushUndo() {
        if (undoStack.size() >= 24) undoStack.erase(undoStack.begin());
        undoStack.push_back(project);
    }

    void undoEdit() {
        if (undoStack.empty()) return;
        project = undoStack.back();
        undoStack.pop_back();
        selected = std::max(0, std::min(selected, (int)project.tracks.size() - 1));
        project.buildClips();
        status = "UNDO";
        if (playing) { cursorSec = currentSec(); startPlay(); }
        else invalidate();
    }

    void addTrack() {
        pushUndo();
        Track t;
        t.index = (int)project.tracks.size() + 1;
        t.name = "TRACK " + std::to_string(t.index);
        std::set<int> used;
        for (auto& x : project.tracks) used.insert(x.target);
        for (int i = 1; i <= 10; ++i) if (!used.count(i)) { t.target = i; break; }
        project.tracks.push_back(std::move(t));
        selected = (int)project.tracks.size() - 1;
        project.buildClips();
        status = "TRACK ADDED";
        invalidate();
    }

    void deleteTrack() {
        if (project.tracks.size() <= 1) return;
        pushUndo();
        project.tracks.erase(project.tracks.begin() + selected);
        selected = std::max(0, selected - 1);
        for (size_t i = 0; i < project.tracks.size(); ++i) project.tracks[i].index = (int)i + 1;
        project.buildClips();
        status = "TRACK DELETED";
        invalidate();
    }

    void showTrackMenu(POINT pt) {
        HMENU m = CreatePopupMenu();
        for (int i = 0; i < (int)project.tracks.size(); ++i)
            AppendMenuA(m, MF_STRING | (i == selected ? MF_CHECKED : 0),
                        CMD_TRACKPICK_BASE + i, project.tracks[i].name.c_str());
        int cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN, pt.x, pt.y, 0, hwnd, nullptr);
        DestroyMenu(m);
        if (cmd >= CMD_TRACKPICK_BASE && cmd < CMD_TRACKPICK_BASE + (int)project.tracks.size()) {
            selected = cmd - CMD_TRACKPICK_BASE;
            invalidate();
        }
    }

    uint32_t quantTick(uint32_t tick) const {
        uint32_t step = std::max(1u, (uint32_t)(project.tpb / 4));
        return ((tick + step / 2) / step) * step;
    }

    bool findPianoNote(int pitch, uint32_t tick, NoteSpan& out) const {
        if (project.tracks.empty()) return false;
        for (auto& c : project.tracks[selected].clips)
            for (auto& n : c.notes)
                if (n.note == pitch && tick >= n.start && tick < n.end) { out = n; return true; }
        return false;
    }

    void addPianoNote(uint32_t start, uint32_t end, int pitch, int vel) {
        if (project.tracks.empty() || pitch < 0 || pitch > 127) return;
        start = quantTick(start);
        end = std::max(start + (uint32_t)project.tpb / 4, quantTick(end));
        pushUndo();
        Track& t = project.tracks[selected];
        t.events.push_back({start, 0x90, (uint8_t)pitch, (uint8_t)std::max(1, std::min(127, vel))});
        t.events.push_back({end, 0x80, (uint8_t)pitch, 0});
        std::stable_sort(t.events.begin(), t.events.end(),
                         [](const MidiEvent& a, const MidiEvent& b) { return a.tick < b.tick; });
        t.end = std::max(t.end, end);
        project.buildClips();
        status = "NOTE ADDED";
        invalidate();
    }

    void deletePianoNote(int pitch, uint32_t tick) {
        NoteSpan n;
        if (!findPianoNote(pitch, tick, n)) return;
        pushUndo();
        Track& t = project.tracks[selected];
        bool off = false, on = false;
        for (auto it = t.events.begin(); it != t.events.end();) {
            if (!on && it->tick == n.start && (it->status & 0xf0) == 0x90 && it->d1 == pitch) {
                it = t.events.erase(it); on = true; continue;
            }
            if (!off && it->tick == n.end && (it->status & 0xf0) == 0x80 && it->d1 == pitch) {
                it = t.events.erase(it); off = true; continue;
            }
            ++it;
        }
        project.buildClips();
        status = "NOTE DELETED";
        invalidate();
    }

    void quantizeTrack() {
        if (project.tracks.empty()) return;
        pushUndo();
        Track& t = project.tracks[selected];
        std::vector<NoteSpan> spans;
        for (auto& c : t.clips) for (auto& n : c.notes) spans.push_back(n);
        std::vector<MidiEvent> keep;
        for (auto& e : t.events) {
            int hi = e.status & 0xf0;
            if (hi != 0x90 && hi != 0x80) keep.push_back(e);
        }
        uint32_t step = std::max(1u, (uint32_t)(project.tpb / 4));
        for (auto& n : spans) {
            uint32_t s = quantTick(n.start);
            uint32_t e = std::max(s + step, quantTick(n.end));
            keep.push_back({s, 0x90, n.note, 100});
            keep.push_back({e, 0x80, n.note, 0});
        }
        std::stable_sort(keep.begin(), keep.end(),
                         [](const MidiEvent& a, const MidiEvent& b) { return a.tick < b.tick; });
        t.events.swap(keep);
        project.buildClips();
        status = "QUANTIZED";
        invalidate();
    }

    void selectTrack(int i) {
        if (project.tracks.empty()) return;
        selected = std::max(0, std::min(i, (int)project.tracks.size() - 1));
        invalidate();
    }

    void liveRefresh() {
        if (!playing) { invalidate(); return; }
        cursorSec = currentSec();
        startPlay();
    }

    void assignTrack(int target) {
        if (project.tracks.empty()) return;
        project.tracks[selected].target = target;
        status = "TRACK TARGET " + std::string(TARGET_NAME[target]);
        liveRefresh();
    }

    void assignRange(int target) {
        if (project.tracks.empty() || !hasRange) return;
        uint32_t a = std::min(rangeStart, rangeEnd), b = std::max(rangeStart, rangeEnd);
        if (b <= a) return;
        project.tracks[rangeTrack].overrides.push_back({a, b, target});
        hasRange = false;
        status = "RANGE TARGET " + std::string(TARGET_NAME[target]);
        liveRefresh();
    }

    void toggleMute(int i) {
        if (i < 0 || i >= (int)project.tracks.size()) return;
        project.tracks[i].mute = !project.tracks[i].mute;
        status = project.tracks[i].mute ? "MUTE ON" : "MUTE OFF";
        liveRefresh();
    }

    void toggleSolo(int i) {
        if (i < 0 || i >= (int)project.tracks.size()) return;
        project.tracks[i].solo = !project.tracks[i].solo;
        status = project.tracks[i].solo ? "SOLO ON" : "SOLO OFF";
        liveRefresh();
    }

    void assignProgram(int prog) {
        if (project.tracks.empty()) return;
        project.tracks[selected].program = prog;
        status = "PROGRAM " + std::to_string(prog);
        liveRefresh();
    }

    void showProgramMenu(POINT pt) {
        HMENU m = CreatePopupMenu();
        AppendMenuA(m, MF_STRING | ((project.tracks.empty() || project.tracks[selected].program < 0) ? MF_CHECKED : 0),
                    CMD_PROGRAM_BASE, "FILE DEFAULT");
        for (int i = 0; i <= 7; ++i) {
            char b[16]; std::snprintf(b, sizeof(b), "PATCH %d", i);
            AppendMenuA(m, MF_STRING |
                        ((!project.tracks.empty() && project.tracks[selected].program == i) ? MF_CHECKED : 0),
                        CMD_PROGRAM_BASE + 1 + i, b);
        }
        int cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN, pt.x, pt.y, 0, hwnd, nullptr);
        DestroyMenu(m);
        if (cmd == CMD_PROGRAM_BASE) { project.tracks[selected].program = -1; liveRefresh(); }
        else if (cmd >= CMD_PROGRAM_BASE + 1 && cmd <= CMD_PROGRAM_BASE + 8) assignProgram(cmd - CMD_PROGRAM_BASE - 1);
    }

    void showTargetMenu(int idBase, POINT pt, bool rangeMode) {
        HMENU m = CreatePopupMenu();
        for (int i = 0; i <= 10; ++i) AppendMenuA(m, MF_STRING, idBase + i, TARGET_NAME[i]);
        int cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN, pt.x, pt.y, 0, hwnd, nullptr);
        DestroyMenu(m);
        if (cmd >= idBase && cmd <= idBase + 10) {
            int target = cmd - idBase;
            if (rangeMode) assignRange(target); else assignTrack(target);
        }
    }

    void showDeviceMenu(POINT pt) {
        HMENU m = CreatePopupMenu();
        if (devices.empty()) AppendMenuA(m, MF_STRING | MF_GRAYED, 0, "No MIDI output");
        for (size_t i = 0; i < devices.size(); ++i)
            AppendMenuA(m, MF_STRING | ((int)i == midiDevice ? MF_CHECKED : 0),
                        CMD_DEV_BASE + (int)i, devices[i].c_str());
        int cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN, pt.x, pt.y, 0, hwnd, nullptr);
        DestroyMenu(m);
        if (cmd >= CMD_DEV_BASE && cmd < CMD_DEV_BASE + (int)devices.size()) {
            stopWorker();
            allOff();
            midiDevice = cmd - CMD_DEV_BASE;
            {
                std::lock_guard<std::mutex> lk(midiMutex);
                if (midi) { midiOutClose(midi); midi = nullptr; }
            }
            localSynth.stop();
            status = "MIDI DEVICE " + devices[midiDevice];
            invalidate();
        }
    }

    void showContext(int track, POINT pt) {
        HMENU m = CreatePopupMenu();
        if (hasRange) {
            uint32_t a = std::min(rangeStart, rangeEnd), b = std::max(rangeStart, rangeEnd);
            char label[64];
            std::snprintf(label, sizeof(label), "RANGE %u..%u ->", a, b);
            HMENU sub = CreatePopupMenu();
            for (int i = 0; i <= 10; ++i) AppendMenuA(sub, MF_STRING, CMD_RANGE_BASE + i, TARGET_NAME[i]);
            AppendMenuA(m, MF_POPUP, (UINT_PTR)sub, label);
        }
        HMENU sub = CreatePopupMenu();
        for (int i = 0; i <= 10; ++i) AppendMenuA(sub, MF_STRING, CMD_TRACK_BASE + i, TARGET_NAME[i]);
        AppendMenuA(m, MF_POPUP, (UINT_PTR)sub, "TRACK ->");
        AppendMenuA(m, MF_SEPARATOR, 0, nullptr);
        HMENU psub = CreatePopupMenu();
        for (int i = 0; i <= 7; ++i) {
            char b[24]; std::snprintf(b, sizeof(b), "PROGRAM %d", i);
            AppendMenuA(psub, MF_STRING, CMD_PROGRAM_BASE + 1 + i, b);
        }
        AppendMenuA(psub, MF_STRING, CMD_PROGRAM_BASE, "FILE DEFAULT");
        AppendMenuA(m, MF_POPUP, (UINT_PTR)psub, "PROGRAM ->");
        AppendMenuA(m, MF_STRING, CMD_CTX_MUTE, "MUTE");
        AppendMenuA(m, MF_STRING, CMD_CTX_SOLO, "SOLO");
        AppendMenuA(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuA(m, MF_STRING, CMD_CTX_SAVEAS, "SAVE AS...");
        int cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN, pt.x, pt.y, 0, hwnd, nullptr);
        DestroyMenu(m);
        if (cmd >= CMD_RANGE_BASE && cmd <= CMD_RANGE_BASE + 10) assignRange(cmd - CMD_RANGE_BASE);
        else if (cmd >= CMD_TRACK_BASE && cmd <= CMD_TRACK_BASE + 10) assignTrack(cmd - CMD_TRACK_BASE);
        else if (cmd == CMD_CTX_MUTE) toggleMute(track);
        else if (cmd == CMD_CTX_SOLO) toggleSolo(track);
        else if (cmd >= CMD_PROGRAM_BASE && cmd <= CMD_PROGRAM_BASE + 8) {
            if (cmd == CMD_PROGRAM_BASE) { project.tracks[track].program = -1; liveRefresh(); }
            else assignProgram(cmd - CMD_PROGRAM_BASE - 1);
        }
        else if (cmd == CMD_CTX_SAVEAS) saveAs();
    }

    void wheel(int delta, POINT pt) {
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
        if (ctrl) {
            if (pianoView) {
                pianoNoteH = std::max(2.0, std::min(12.0, pianoNoteH * (delta > 0 ? 1.16 : 1 / 1.16)));
                scrollY = (int)((127 - pitchAtY(pt.y)) * pianoNoteH);
            } else {
                double old = rowH;
                rowH = std::max(24.0, std::min(84.0, rowH * (delta > 0 ? 1.16 : 1 / 1.16)));
                double content = (pt.y - trackTop() + scrollY) / old;
                scrollY = (int)(content * rowH - (pt.y - trackTop()));
            }
        } else if (alt) {
            double old = pps;
            double sec = (pt.x - viewLeft() + scrollX - 8) / old;
            pps = std::max(12.0, std::min(320.0, pps * (delta > 0 ? 1.18 : 1 / 1.18)));
            scrollX = (int)(sec * pps + 8 - (pt.x - viewLeft()));
        } else {
            scrollY -= (delta > 0 ? 1 : -1) * (int)(rowH * 3);
        }
        updateScroll(); invalidate();
    }

    void onLeftDown(int x, int y) {
        if (PtInRect(&bpmHit, {x, y})) {
            bpmEditing = true;
            bpmText.clear();
            invalidate();
            return;
        }
        if (!project.tracks.empty() && x >= viewLeft() && y >= arrTop() && y < trackTop()) {
            double sec = (x - viewLeft() + scrollX - 8) / pps;
            bool wasPlaying = playing;
            seekTo(sec, false);
            if (wasPlaying) startPlay();
            return;
        }
        for (auto& b : buttons) {
            if (PtInRect(&b.r, {x, y})) {
                switch (b.id) {
                case CMD_OPEN: openFile(); break;
                case CMD_SAVE: save(); break;
                case CMD_SAVEAS: saveAs(); break;
                case CMD_AUTOMAP: autoMap(); break;
                case CMD_PLAY: startPlay(); break;
                case CMD_PAUSE: pausePlay(); break;
                case CMD_STOP: stopPlay(); break;
                case CMD_ALLOFF: allOff(); status = "ALL NOTES OFF"; invalidate(); break;
                case CMD_DEVICE: { POINT p{x, y}; ClientToScreen(hwnd, &p); if (!devices.empty()) showDeviceMenu(p); } break;
                case CMD_TARGET: { POINT p{x, y}; ClientToScreen(hwnd, &p); showTargetMenu(CMD_TRACK_BASE, p, false); } break;
                case CMD_PROGRAM: { POINT p{x, y}; ClientToScreen(hwnd, &p); if (!project.tracks.empty()) showProgramMenu(p); } break;
                case CMD_MUTE: toggleMute(selected); break;
                case CMD_SOLO: toggleSolo(selected); break;
                case CMD_BPMDOWN: setBpm((int)(project.bpm() + 0.5) - 1); break;
                case CMD_BPMUP: setBpm((int)(project.bpm() + 0.5) + 1); break;
                case CMD_VIEW:
                    previewOff();
                    pianoView = !pianoView;
                    scrollX = 0;
                    scrollY = pianoView ? (int)((127 - 60) * pianoNoteH) : 0;
                    updateScroll();
                    invalidate();
                    break;
                case CMD_ADDTRACK: addTrack(); break;
                case CMD_DELTRACK: deleteTrack(); break;
                case CMD_UNDO: undoEdit(); break;
                case CMD_QUANT: quantizeTrack(); break;
                case CMD_VELDOWN: editVel = std::max(1, editVel - 8); invalidate(); break;
                case CMD_VELUP: editVel = std::min(127, editVel + 8); invalidate(); break;
                case CMD_TRACKSEL: { POINT p{x, y}; ClientToScreen(hwnd, &p); showTrackMenu(p); } break;
                case CMD_OPENPMD: openPmd(); break;
                case CMD_FILE: { POINT p{x, y}; ClientToScreen(hwnd, &p); showFileMenu(p); } break;
                case CMD_EDITMENU: { POINT p{x, y}; ClientToScreen(hwnd, &p); showEditMenu(p); } break;
                case CMD_BOARDMENU: { POINT p{x, y}; ClientToScreen(hwnd, &p); showBoardMenu(p); } break;
                default: break;
                }
                return;
            }
        }
        if (project.tracks.empty()) return;
        if (pianoView) {
            if (x < viewLeft() && y >= trackTop() && y < streamTop()) {
                previewOn(pitchAtY(y));
                SetCapture(hwnd);
                return;
            }
            if (x >= viewLeft() && y >= trackTop() && y < streamTop()) {
                uint32_t tick = quantTick(tickAtX(x));
                int pitch = pitchAtY(y);
                NoteSpan n;
                if (!findPianoNote(pitch, tick, n)) {
                    pianoDrag = true;
                    pianoStart = tick;
                    pianoEnd = tick + std::max(1u, (uint32_t)project.tpb / 4);
                    pianoPitch = pitch;
                    SetCapture(hwnd);
                    invalidate();
                }
            }
            return;
        }
        if (x < HEADER_W && y >= trackTop()) {
            int i = (int)((y - trackTop() + scrollY) / rowH);
            if (i >= 0 && i < (int)project.tracks.size()) {
                if (x >= HEADER_W - 60 && x <= HEADER_W - 42) { toggleMute(i); selectTrack(i); return; }
                if (x >= HEADER_W - 38 && x <= HEADER_W - 20) { toggleSolo(i); selectTrack(i); return; }
                selectTrack(i);
            }
            return;
        }
        if (x >= HEADER_W && y >= trackTop()) {
            int i = (int)((y - trackTop() + scrollY) / rowH);
            if (i >= 0 && i < (int)project.tracks.size()) {
                selectTrack(i);
                rangeTrack = i;
                rangeStart = rangeEnd = tickAtX(x);
                hasRange = false;
                dragging = true;
                SetCapture(hwnd);
            }
        }
    }

    void onLeftUp() {
        if (previewActive) {
            previewOff();
            ReleaseCapture();
            return;
        }
        if (pianoDrag) {
            pianoDrag = false;
            ReleaseCapture();
            addPianoNote(pianoStart, std::max(pianoEnd, pianoStart + (uint32_t)project.tpb / 4), pianoPitch, editVel);
            return;
        }
        if (dragging) {
            dragging = false;
            ReleaseCapture();
            if (rangeEnd > rangeStart + project.tpb / 8) hasRange = true;
            else hasRange = false;
            invalidate();
        }
    }

    void onRight(int x, int y) {
        if (project.tracks.empty()) return;
        if (pianoView) {
            if (x >= viewLeft() && y >= trackTop() && y < streamTop()) {
                deletePianoNote(pitchAtY(y), quantTick(tickAtX(x)));
            }
            return;
        }
        int i = (int)((y - trackTop() + scrollY) / rowH);
        if (i < 0 || i >= (int)project.tracks.size()) return;
        selectTrack(i);
        if (x >= HEADER_W) {
            uint32_t tick = tickAtX(x);
            if (!hasRange) {
                for (auto& c : project.tracks[i].clips) {
                    if (tick >= c.start && tick < c.end) {
                        rangeStart = c.start; rangeEnd = c.end;
                        hasRange = true; rangeTrack = i; break;
                    }
                }
            }
        }
        POINT p{x, y}; ClientToScreen(hwnd, &p);
        showContext(i, p);
    }

    void mouseMove(int x, int y, bool middle) {
        if (middle && panning) {
            scrollX = dragPt.x - x + scrollX;
            scrollY = dragPt.y - y + scrollY;
            dragPt = {x, y};
            updateScroll(); invalidate();
        } else if (dragging) {
            rangeEnd = tickAtX(x);
            invalidate();
        } else if (previewActive) {
            int p = pitchAtY(y);
            if (p != previewPitch && x < viewLeft()) previewOn(p);
        } else if (pianoDrag) {
            uint32_t t = quantTick(tickAtX(x));
            pianoEnd = std::max(pianoStart + (uint32_t)project.tpb / 4, t);
            invalidate();
        }
    }

    void onMiddleDown(int x, int y) {
        panning = true;
        dragPt = {x, y};
        SetCapture(hwnd);
    }
    void onMiddleUp() { panning = false; ReleaseCapture(); }

    bool onChar(uint32_t ch) {
        if (!bpmEditing) return false;
        if (ch >= '0' && ch <= '9' && bpmText.size() < 3) {
            bpmText.push_back((char)ch);
            invalidate();
        } else if (ch == '' && !bpmText.empty()) {
            bpmText.pop_back();
            invalidate();
        }
        return true;
    }

    bool onKey(int vk) {
        if (bpmEditing) {
            if (vk == VK_RETURN) {
                int v = bpmText.empty() ? (int)(project.bpm() + 0.5) : std::atoi(bpmText.c_str());
                bpmEditing = false;
                setBpm(v);
                return true;
            }
            if (vk == VK_ESCAPE) { bpmEditing = false; invalidate(); return true; }
            return true;
        }
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        if (vk == VK_SPACE) { togglePlay(); return true; }
        if (vk == VK_HOME) { seekTo(0.0, false); if (playing) startPlay(); return true; }
        if (vk == VK_END) { seekTo(duration(), false); if (playing) startPlay(); return true; }
        if (vk == VK_LEFT) { seekRelative(-5.0); return true; }
        if (vk == VK_RIGHT) { seekRelative(5.0); return true; }
        if (vk == VK_UP || vk == VK_DOWN) {
            if (!project.tracks.empty()) selectTrack(selected + ((vk == VK_UP) ? -1 : 1));
            return true;
        }
        if (ctrl && vk == 'S') { if (shift) saveAs(); else save(); return true; }
        if (ctrl && vk == 'O') { openFile(); return true; }
        if (ctrl && vk == 'A') { autoMap(); return true; }
        if (ctrl && vk == 'Z') { undoEdit(); return true; }
        if (!ctrl && vk == 'P') { pianoView = !pianoView; scrollY = 0; updateScroll(); invalidate(); return true; }
        if (!ctrl && vk == 'Q') { quantizeTrack(); return true; }
        if (!ctrl && vk == 'M' && !project.tracks.empty()) { toggleMute(selected); return true; }
        if (!ctrl && vk == 'S' && !project.tracks.empty()) { toggleSolo(selected); return true; }
        if (vk == VK_ESCAPE) { stopPlay(); return true; }
        return false;
    }

    void onTimer() {
        if (!playing) return;
        if (pmdLoaded) { invalidate(); return; }
        double sec = currentSec();
        int px = viewLeft() + 8 + (int)(sec * pps) - scrollX;
        if (px > width - 70) {
            scrollX += viewW() / 2;
            updateScroll();
        }
        invalidate();
    }
};

static Host* g_host = nullptr;

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    Host* h = g_host;
    if (!h) return DefWindowProcA(hwnd, msg, wp, lp);
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: h->paint(); return 0;
    case WM_SIZE:
        h->width = LOWORD(lp); h->height = HIWORD(lp);
        h->updateScroll(); h->invalidate(); return 0;
    case WM_TIMER: h->onTimer(); return 0;
    case WM_KEYDOWN:
        if (h->onKey((int)wp)) return 0;
        return DefWindowProcA(hwnd, msg, wp, lp);
    case WM_CHAR:
        if (h->onChar((uint32_t)wp)) return 0;
        return DefWindowProcA(hwnd, msg, wp, lp);
    case WM_LBUTTONDOWN: h->onLeftDown(GET_X_LPARAM(lp), GET_Y_LPARAM(lp)); return 0;
    case WM_LBUTTONUP: h->onLeftUp(); return 0;
    case WM_MOUSEMOVE:
        h->mouseMove(GET_X_LPARAM(lp), GET_Y_LPARAM(lp), (wp & MK_MBUTTON) != 0); return 0;
    case WM_MBUTTONDOWN: h->onMiddleDown(GET_X_LPARAM(lp), GET_Y_LPARAM(lp)); return 0;
    case WM_MBUTTONUP: h->onMiddleUp(); return 0;
    case WM_RBUTTONUP: h->onRight(GET_X_LPARAM(lp), GET_Y_LPARAM(lp)); return 0;
    case WM_MOUSEWHEEL: {
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        ScreenToClient(hwnd, &p);
        h->wheel(GET_WHEEL_DELTA_WPARAM(wp), p);
        return 0;
    }
    case WM_HSCROLL: {
        SCROLLINFO si{}; si.cbSize = sizeof(si); si.fMask = SIF_ALL;
        GetScrollInfo(hwnd, SB_HORZ, &si);
        int pos = si.nPos;
        switch (LOWORD(wp)) {
        case SB_LINELEFT: pos -= 30; break;
        case SB_LINERIGHT: pos += 30; break;
        case SB_PAGELEFT: pos -= h->viewW(); break;
        case SB_PAGERIGHT: pos += h->viewW(); break;
        case SB_THUMBTRACK: pos = si.nTrackPos; break;
        default: break;
        }
        h->scrollX = pos; h->updateScroll(); h->invalidate(); return 0;
    }
    case WM_VSCROLL: {
        SCROLLINFO si{}; si.cbSize = sizeof(si); si.fMask = SIF_ALL;
        GetScrollInfo(hwnd, SB_VERT, &si);
        int pos = si.nPos;
        switch (LOWORD(wp)) {
        case SB_LINEUP: pos -= (int)h->rowH; break;
        case SB_LINEDOWN: pos += (int)h->rowH; break;
        case SB_PAGEUP: pos -= h->viewH(); break;
        case SB_PAGEDOWN: pos += h->viewH(); break;
        case SB_THUMBTRACK: pos = si.nTrackPos; break;
        default: break;
        }
        h->scrollY = pos; h->updateScroll(); h->invalidate(); return 0;
    }
    case WM_APP + 2: h->invalidate(); return 0;
    case WM_CLOSE: h->stopPlay(); DestroyWindow(hwnd); return 0;
    case WM_DESTROY:
        h->stopPlay();
        if (h->midi) { midiOutClose(h->midi); h->midi = nullptr; }
        h->board.close();
        h->localSynth.unloadPmd();
        h->localSynth.stop();
        if (h->memBmp) { DeleteObject(h->memBmp); h->memBmp = nullptr; }
        if (h->memDC) { DeleteDC(h->memDC); h->memDC = nullptr; }
        timeEndPeriod(1);
        PostQuitMessage(0); return 0;
    default: break;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int show) {
    SetProcessDPIAware();
    HANDLE one = CreateMutexA(nullptr, TRUE, "OPNA_STUDIO_HOST_CPP_SINGLE");
    if (one && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND old = FindWindowA("OPNAStudioHostCPP", nullptr);
        if (old) { ShowWindow(old, SW_RESTORE); SetForegroundWindow(old); }
        return 0;
    }
    Host host;
    g_host = &host;
    host.createFonts();
    WNDCLASSA wc{};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.hIcon = LoadIconA(inst, MAKEINTRESOURCEA(1));
    wc.lpszClassName = "OPNAStudioHostCPP";
    RegisterClassA(&wc);
    RECT r{0, 0, 1320, 820};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW | WS_HSCROLL | WS_VSCROLL, FALSE);
    host.hwnd = CreateWindowExA(0, wc.lpszClassName, "OPNA STUDIO // MIDI HOST (C++)",
        WS_OVERLAPPEDWINDOW | WS_HSCROLL | WS_VSCROLL,
        CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
        nullptr, nullptr, inst, nullptr);
    if (!host.hwnd) return 1;
    if (wc.hIcon) SendMessageA(host.hwnd, WM_SETICON, ICON_SMALL, (LPARAM)wc.hIcon);
    host.width = 1320; host.height = 820;
    if (__argc > 1) {
        std::string path = __argv[1];
        std::string ext;
        size_t dot = path.find_last_of('.');
        if (dot != std::string::npos) ext = path.substr(dot);
        for (auto& c : ext) c = (char)std::tolower((unsigned char)c);
        std::string err;
        if (ext == ".m" || ext == ".pmd") {
            if (host.localSynth.loadPmd(path, err)) {
                host.pmdLoaded = true;
                host.pmdPath = path;
                host.pmdTitle = host.localSynth.pmdTitle();
                host.pmdTitleW = sjisToWide(host.pmdTitle);
                host.pmdPathW = acpToWide(path);
                host.status = "PMD LOADED";
            } else {
                host.status = err;
            }
        } else if (host.project.load(path, err)) {
            host.status = std::string("IMPORTED ") + path;
        } else {
            host.status = err;
        }
    }
    host.updateScroll();
    ShowWindow(host.hwnd, show);
    SetFocus(host.hwnd);
    timeBeginPeriod(1);
    SetTimer(host.hwnd, 1, 30, nullptr);
    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    host.destroyFonts();
    return (int)msg.wParam;
}
