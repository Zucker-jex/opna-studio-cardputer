#include "local_synth.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <atomic>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

#include "pfm/opna.h"
#include "notes.h"
extern "C" {
#include "patches.h"
}
#include "drum_map.h"
#include "pfm/player.h"
#include <cstdio>
#include <vector>

namespace {
constexpr int SR = 48000;
constexpr int SRC_N = 1024;
constexpr int BUF_FRAMES = 1024;
constexpr int BUF_COUNT = 3;

struct Evt { uint8_t s, d1, d2; };
struct Voice {
    bool on = false;
    uint8_t note = 0, ch = 0, vel = 0, patch = 0;
    uint64_t age = 0;
};
struct Buf {
    int16_t pcm[BUF_FRAMES * 2];
    WAVEHDR hdr{};
};
}

struct LocalSynth::Impl {
    struct opna chip{};
    std::mutex qm;
    std::deque<Evt> queue;
    std::atomic<bool> run{false};
    std::thread audio;
    HWAVEOUT wo = nullptr;
    Buf bufs[BUF_COUNT];
    Voice fm[6], ssg[3];
    uint8_t prog[16]{};
    uint64_t age = 0;
    uint32_t phase = 0;
    int16_t src[2 * (SRC_N + 1)]{};
    int have = 0;
    pfm_player* pmd = nullptr;
    bool pmdReady = false;
    std::atomic<bool> pmdPlaying{false};
    std::atomic<bool> pmdPaused{false};
    mutable std::mutex pmdMutex;
    std::vector<uint8_t> pmdFile;
    std::string pmdTitle;
    LocalSynth::RegSink regSink;
    std::atomic<bool> pmdMute{false};
    static void reg_tramp(void* u, unsigned addr, unsigned data, uint32_t frame) {
        auto* self = static_cast<Impl*>(u);
        if (self->regSink) self->regSink((uint8_t)addr, (uint8_t)data, frame);
    }

    void write(uint32_t reg, uint32_t val) { opna_writereg(&chip, reg, val); }

    void fm_key(int slot, int on) {
        unsigned b = slot >= 3 ? 4u : 0u, c = (unsigned)slot % 3u;
        write(0x28, (on ? 0xF0u : 0u) | b | c);
    }

    void fm_patch(int slot, int patch) {
        const struct st_patch* p = &st_patches[patch % ST_PATCHES];
        unsigned b = slot >= 3 ? 0x100u : 0u, c = (unsigned)slot % 3u;
        for (int s = 0; s < 4; ++s) {
            const struct st_op* o = &p->op[s];
            unsigned r = 0x30u + b + c + 4u * (unsigned)s;
            write(r, ((unsigned)o->det << 4) | (o->mul & 15));
            write(r + 0x10, o->tl & 0x7f);
            write(r + 0x20, ((unsigned)o->ks << 6) | (o->ar & 31));
            write(r + 0x30, o->dr & 31);
            write(r + 0x40, o->sr & 31);
            write(r + 0x50, ((unsigned)o->sl << 4) | (o->rr & 15));
        }
        write(0xB0 + b + c, ((unsigned)p->fb << 3) | (p->alg & 7));
        write(0xB4 + b + c, 0xC0);
    }

    void fm_freq(int slot, int note) {
        if (note < 0) note = 0;
        if (note > 127) note = 127;
        unsigned b = slot >= 3 ? 0x100u : 0u, c = (unsigned)slot % 3u;
        unsigned blk = studio_note_blk[note], fnum = studio_note_fnum[note];
        write(0xA4 + b + c, (blk << 3) | (fnum >> 8));
        write(0xA0 + b + c, fnum & 0xff);
    }

    void fm_note_on(int slot, int note, int vel, int patch) {
        fm_key(slot, 0);
        fm_patch(slot, patch);
        fm_freq(slot, note);
        const struct st_patch* p = &st_patches[patch % ST_PATCHES];
        int att = (127 - vel) * 48 / 127;
        unsigned b = slot >= 3 ? 0x100u : 0u, c = (unsigned)slot % 3u;
        for (int s = 0; s < 4; ++s) {
            int tl = p->op[s].tl + ((st_patch_carriers(p->alg) & (1u << s)) ? att : 0);
            if (tl > 127) tl = 127;
            write(0x40 + b + c + 4u * (unsigned)s, (unsigned)tl);
        }
        fm_key(slot, 1);
    }

    void ssg_freq(int ch, int note) {
        if (note < 0) note = 0;
        if (note > 127) note = 127;
        unsigned tp = studio_note_ssg[note];
        write(0x00 + 2u * (unsigned)ch, tp & 0xff);
        write(0x01 + 2u * (unsigned)ch, (tp >> 8) & 0x0f);
    }

    void ssg_note_on(int ch, int note, int vel) {
        ssg_freq(ch, note);
        int v = vel * 15 / 127;
        if (v < 1) v = 1;
        write(0x08 + (unsigned)ch, (unsigned)v);
    }

    void allOff() {
        for (int i = 0; i < 6; ++i)
            if (fm[i].on) { fm_key(i, 0); fm[i].on = false; }
        for (int i = 0; i < 3; ++i)
            if (ssg[i].on) { write(0x08 + i, 0); ssg[i].on = false; }
    }

    int pick(Voice* pool, int n, int ch, int note) {
        for (int i = 0; i < n; ++i)
            if (pool[i].on && pool[i].ch == ch && pool[i].note == note) return i;
        for (int i = 0; i < n; ++i) if (!pool[i].on) return i;
        int oldest = 0;
        for (int i = 1; i < n; ++i) if (pool[i].age < pool[oldest].age) oldest = i;
        return oldest;
    }

    void apply(const Evt& e) {
        int ch = e.s & 0x0f;
        int hi = e.s & 0xf0;
        if (hi == 0x90 && e.d2) {
            if (ch == 9) {
                int d = drumVoiceForNote(e.d1);
                if (d >= 0) {
                    int lvl = e.d2 * 31 / 127;
                    if (lvl < 1) lvl = 1;
                    write(0x18 + (unsigned)d, 0xC0u | (unsigned)lvl);
                    write(0x10, 1u << (unsigned)d);
                }
            } else if (ch < 9) {
                bool useSsg = ch >= 6;
                Voice* pool = useSsg ? ssg : fm;
                int n = useSsg ? 3 : 6;
                int i = pick(pool, n, ch, e.d1);
                Voice& v = pool[i];
                if (v.on) {
                    if (useSsg) write(0x08 + i, 0); else fm_key(i, 0);
                }
                v.on = true; v.note = e.d1; v.ch = (uint8_t)ch; v.vel = e.d2;
                v.patch = prog[ch]; v.age = ++age;
                if (useSsg) ssg_note_on(i, e.d1, e.d2);
                else fm_note_on(i, e.d1, e.d2, prog[ch]);
            }
        } else if (hi == 0x80 || (hi == 0x90 && !e.d2)) {
            for (int i = 0; i < 6; ++i)
                if (fm[i].on && fm[i].ch == ch && fm[i].note == e.d1) { fm_key(i, 0); fm[i].on = false; }
            for (int i = 0; i < 3; ++i)
                if (ssg[i].on && ssg[i].ch == ch && ssg[i].note == e.d1) { write(0x08 + i, 0); ssg[i].on = false; }
        } else if (hi == 0xc0) {
            prog[ch] = e.d1 % ST_PATCHES;
        } else if (hi == 0xb0 && (e.d1 == 120 || e.d1 == 123)) {
            allOff();
        }
    }

    void drain() {
        std::deque<Evt> q;
        { std::lock_guard<std::mutex> lk(qm); q.swap(queue); }
        for (auto& e : q) apply(e);
    }

    void fillNative(int16_t* buf, int frames) {
        if (pmdPlaying) {
            std::lock_guard<std::mutex> lk(pmdMutex);
            if (pmdPaused || !pmd) memset(buf, 0, (size_t)frames * 2 * sizeof(int16_t));
            else {
                pfm_player_render(pmd, buf, (size_t)frames);
                if (pmdMute) memset(buf, 0, (size_t)frames * 2 * sizeof(int16_t));
            }
        } else {
            drain();
            opna_mix(&chip, buf, (unsigned)frames);
        }
    }

    void fillSrc() {
        src[0] = src[2 * (SRC_N - 1)];
        src[1] = src[2 * (SRC_N - 1) + 1];
        fillNative(src + 2, SRC_N - 1);
        have = SRC_N;
        phase -= (uint32_t)(SRC_N - 1) << 16;
    }

    void render(int16_t* out, int frames) {
        if (have == 0) {
            fillNative(src, SRC_N);
            have = SRC_N;
        }
        const uint32_t step = (uint32_t)(((uint64_t)PFM_MIX_RATE << 16) / SR);
        for (int i = 0; i < frames; ++i) {
            while ((phase >> 16) + 1 >= (uint32_t)have) fillSrc();
            unsigned idx = phase >> 16;
            unsigned frac = phase & 0xffff;
            for (int c = 0; c < 2; ++c) {
                int32_t a = src[idx * 2 + c];
                int32_t b = src[(idx + 1) * 2 + c];
                out[i * 2 + c] = (int16_t)(a + (((b - a) * (int32_t)frac) >> 16));
            }
            phase += step;
        }
    }

    void loop() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
        for (auto& b : bufs) {
            ZeroMemory(&b.hdr, sizeof(b.hdr));
            b.hdr.lpData = (LPSTR)b.pcm;
            b.hdr.dwBufferLength = sizeof(b.pcm);
            waveOutPrepareHeader(wo, &b.hdr, sizeof(b.hdr));
            render(b.pcm, BUF_FRAMES);
            waveOutWrite(wo, &b.hdr, sizeof(b.hdr));
        }
        while (run) {
            bool did = false;
            for (auto& b : bufs) {
                if (b.hdr.dwFlags & WHDR_DONE) {
                    render(b.pcm, BUF_FRAMES);
                    waveOutWrite(wo, &b.hdr, sizeof(b.hdr));
                    did = true;
                }
            }
            if (!did) Sleep(2);
        }
    }

    bool loadPmd(const std::string& path, std::string& err) {
        stop();
        pmdReady = false;
        pmdPlaying = false;
        pmdPaused = false;
        pmd = nullptr;
        pmdFile.clear();
        pmdTitle.clear();
        FILE* f = fopen(path.c_str(), "rb");
        if (!f) { err = "PMD OPEN FAILED"; return false; }
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (n <= 0 || n > 0xffff) { fclose(f); err = "PMD SIZE INVALID"; return false; }
        pmdFile.resize((size_t)n);
        size_t got = fread(pmdFile.data(), 1, (size_t)n, f);
        fclose(f);
        if (got != (size_t)n) { err = "PMD READ FAILED"; pmdFile.clear(); return false; }
        pfm_player* p = pfm_player_instance();
        pfm_player_init(p);
        if (!pfm_player_load(p, pmdFile.data(), pmdFile.size())) {
            pmdFile.clear();
            err = "NOT A PMD FILE";
            return false;
        }
        pfm_player_set_reg_callback(p, &Impl::reg_tramp, this);
        pmd = p;
        pmdReady = true;
        const char* t = pfm_player_get_title(p);
        pmdTitle = t ? t : "";
        err.clear();
        return true;
    }

    void unloadPmd() {
        stopPmd();
        pmdReady = false;
        pmd = nullptr;
        pmdFile.clear();
        pmdTitle.clear();
    }

    bool startPmd() {
        if (!pmdReady || !pmd) return false;
        pmdPlaying = true;
        pmdPaused = false;
        if (!start()) { pmdPlaying = false; return false; }
        return true;
    }

    bool restartPmd() {
        if (!pmdReady || !pmd) return false;
        pfm_player_init(pmd);
        if (!pfm_player_load(pmd, pmdFile.data(), pmdFile.size())) return false;
        pfm_player_set_reg_callback(pmd, &Impl::reg_tramp, this);
        pmdPlaying = true;
        pmdPaused = false;
        if (!start()) { pmdPlaying = false; return false; }
        return true;
    }

    void pausePmd(bool paused) { pmdPaused = paused; }
    void stopPmd() {
        pmdPlaying = false;
        pmdPaused = false;
        stop();
    }

    bool start() {
        if (run) return true;
        stop();
        opna_reset(&chip);
        write(0x07, 0x38);
        write(0x11, 0x3f);
        for (int i = 0; i < 16; ++i) prog[i] = (uint8_t)(i % ST_PATCHES);
        memset(fm, 0, sizeof(fm));
        memset(ssg, 0, sizeof(ssg));
        { std::lock_guard<std::mutex> lk(qm); queue.clear(); }
        have = 0;
        phase = 0;
        WAVEFORMATEX fmt{};
        fmt.wFormatTag = WAVE_FORMAT_PCM;
        fmt.nChannels = 2;
        fmt.nSamplesPerSec = SR;
        fmt.wBitsPerSample = 16;
        fmt.nBlockAlign = 4;
        fmt.nAvgBytesPerSec = SR * 4;
        if (waveOutOpen(&wo, WAVE_MAPPER, &fmt, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
            wo = nullptr;
            return false;
        }
        run = true;
        audio = std::thread([this]() { loop(); });
        return true;
    }

    void stop() {
        if (run) {
            run = false;
            if (audio.joinable()) audio.join();
        }
        if (wo) {
            waveOutReset(wo);
            for (auto& b : bufs) {
                if (b.hdr.dwFlags & WHDR_PREPARED)
                    waveOutUnprepareHeader(wo, &b.hdr, sizeof(b.hdr));
            }
            waveOutClose(wo);
            wo = nullptr;
        }
    }
};

LocalSynth::LocalSynth() : impl(new Impl()) {}
LocalSynth::~LocalSynth() { impl->stop(); delete impl; }
bool LocalSynth::start() { return impl->start(); }
void LocalSynth::stop() { impl->stop(); }
bool LocalSynth::running() const { return impl->run; }
void LocalSynth::push(uint8_t s, uint8_t d1, uint8_t d2) {
    std::lock_guard<std::mutex> lk(impl->qm);
    if (impl->queue.size() < 1024) impl->queue.push_back({s, d1, d2});
}
bool LocalSynth::loadPmd(const std::string& p, std::string& e) { return impl->loadPmd(p, e); }
void LocalSynth::unloadPmd() { impl->unloadPmd(); }
bool LocalSynth::startPmd() { return impl->startPmd(); }
bool LocalSynth::restartPmd() { return impl->restartPmd(); }
void LocalSynth::pausePmd(bool p) { impl->pausePmd(p); }
void LocalSynth::stopPmd() { impl->stopPmd(); }
bool LocalSynth::pmdLoaded() const { return impl->pmdReady; }
std::string LocalSynth::pmdTitle() const { return impl->pmdTitle; }
void LocalSynth::setPmdRegSink(RegSink sink) { impl->regSink = std::move(sink); }
void LocalSynth::setPmdMute(bool mute) { impl->pmdMute = mute; }
void LocalSynth::pmdLevels(uint8_t out[22]) const {
    for (int i = 0; i < 22; ++i) out[i] = 0;
    if (!impl->pmdReady || !impl->pmd) return;
    std::lock_guard<std::mutex> lk(impl->pmdMutex);
    struct pmd_track_view v[22];
    pfm_player_track_snapshot_all(impl->pmd, v);
    for (int i = 0; i < 22; ++i) out[i] = v[i].playing ? v[i].volume : 0;
}
