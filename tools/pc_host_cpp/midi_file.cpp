#include "midi_file.h"
#include <algorithm>
#include <cstring>
#include <fstream>

static uint16_t rd16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t rd32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static uint32_t rdvlq(const std::vector<uint8_t>& d, size_t& p) {
    uint32_t v = 0;
    for (int i = 0; i < 4 && p < d.size(); ++i) {
        uint8_t b = d[p++];
        v = (v << 7) | (b & 0x7f);
        if (!(b & 0x80)) break;
    }
    return v;
}
static void wr32(std::vector<uint8_t>& d, uint32_t v) {
    d.push_back((uint8_t)(v >> 24)); d.push_back((uint8_t)(v >> 16));
    d.push_back((uint8_t)(v >> 8)); d.push_back((uint8_t)v);
}
static void wr16(std::vector<uint8_t>& d, uint16_t v) {
    d.push_back((uint8_t)(v >> 8)); d.push_back((uint8_t)v);
}
static void wrvlq(std::vector<uint8_t>& d, uint32_t v) {
    uint8_t b[5]; int n = 0;
    b[n++] = (uint8_t)(v & 0x7f);
    while (v >>= 7) b[n++] = (uint8_t)((v & 0x7f) | 0x80);
    while (n) d.push_back(b[--n]);
}

static std::vector<Track> splitChannels(const std::vector<Track>& in) {
    std::vector<Track> out;
    int index = 1;
    for (auto& src : in) {
        if (src.channels.size() <= 1) {
            Track t = src;
            t.index = index++;
            out.push_back(std::move(t));
            continue;
        }
        for (int ch : src.channels) {
            Track t;
            t.index = index++;
            t.name = (src.name.empty() || src.name.rfind("Track ", 0) == 0)
                         ? ("CH" + std::to_string(ch)) : (src.name + " CH" + std::to_string(ch));
            t.channels.insert(ch);
            for (auto& e : src.events) {
                if ((e.status & 0x0f) + 1 != ch) continue;
                t.events.push_back(e);
                t.end = std::max(t.end, e.tick);
                if ((e.status & 0xf0) == 0x90 && e.d2) t.notes++;
            }
            out.push_back(std::move(t));
        }
    }
    return out;
}

bool Project::load(const std::string& p, std::string& err) {
    std::ifstream f(p, std::ios::binary);
    if (!f) { err = "cannot open file"; return false; }
    std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), {});
    if (d.size() < 18 || memcmp(d.data(), "MThd", 4)) { err = "not a MIDI file"; return false; }
    uint32_t hlen = rd32(d.data() + 4);
    if (hlen < 6 || d.size() < 8 + hlen) { err = "bad MIDI header"; return false; }
    uint16_t format = rd16(d.data() + 8);
    (void)format;
    uint16_t ntracks = rd16(d.data() + 10);
    tpb = rd16(d.data() + 12);
    if (!tpb) { err = "invalid PPQ"; return false; }
    tracks.clear();
    tempos.clear();
    tempos.push_back({0, 500000});
    size_t pos = 8 + hlen;
    for (int ti = 0; ti < ntracks && pos + 8 <= d.size(); ++ti) {
        if (memcmp(d.data() + pos, "MTrk", 4)) { pos++; --ti; continue; }
        uint32_t len = rd32(d.data() + pos + 4);
        size_t end = pos + 8 + len;
        if (end > d.size()) { err = "truncated track"; return false; }
        size_t q = pos + 8;
        uint32_t tick = 0;
        uint8_t running = 0;
        Track tr;
        tr.index = ti + 1;
        tr.name = "Track " + std::to_string(ti + 1);
        while (q < end) {
            tick += rdvlq(d, q);
            if (q >= end) break;
            uint8_t b = d[q];
            uint8_t status = 0;
            if (b & 0x80) { status = b; q++; if (status < 0xf0) running = status; }
            else status = running;
            if (!status) { q++; continue; }
            if (status == 0xff) {
                if (q >= end) break;
                uint8_t type = d[q++];
                uint32_t n = rdvlq(d, q);
                if (q + n > end) { q = end; break; }
                if (type == 0x03 && n) tr.name.assign((const char*)&d[q], n);
                else if (type == 0x51 && n >= 3) {
                    uint32_t tempo = ((uint32_t)d[q] << 16) | ((uint32_t)d[q + 1] << 8) | d[q + 2];
                    if (tempo) tempos.push_back({tick, tempo});
                }
                q += n;
                continue;
            }
            if (status == 0xf0 || status == 0xf7) {
                uint32_t n = rdvlq(d, q);
                q += n;
                continue;
            }
            if (status >= 0xf1 && status <= 0xfe) { q += 1; continue; }
            int hi = status & 0xf0;
            int n = (hi == 0xc0 || hi == 0xd0) ? 1 : 2;
            if (q + n > end) break;
            uint8_t d1 = d[q++];
            uint8_t d2 = n == 2 ? d[q++] : 0;
            if (hi >= 0x80 && hi <= 0xe0) {
                tr.events.push_back({tick, status, d1, d2});
                tr.channels.insert((status & 0x0f) + 1);
                if (hi == 0x90 && d2) tr.notes++;
            }
        }
        tr.end = tick;
        if (!tr.events.empty()) tracks.push_back(std::move(tr));
        pos = end;
    }
    bool merged = false;
    for (auto& t : tracks) merged = merged || t.channels.size() > 1;
    if (merged) tracks = splitChannels(tracks);
    std::sort(tempos.begin(), tempos.end());
    std::map<uint32_t, uint32_t> dedup;
    for (auto& t : tempos) dedup[t.first] = t.second;
    tempos.clear();
    for (auto& kv : dedup) tempos.push_back({kv.first, kv.second});
    autoMap();
    buildClips();
    this->path = p;
    return true;
}

int Project::targetAt(const Track& t, uint32_t tick) const {
    for (auto it = t.overrides.rbegin(); it != t.overrides.rend(); ++it)
        if (tick >= it->start && tick < it->end) return it->target;
    return t.target;
}

std::vector<RoutedEvent> Project::routed(const Track& t) const {
    std::vector<RoutedEvent> out;
    std::map<uint32_t, std::vector<int>> open;
    for (auto& e : t.events) {
        int target = targetAt(t, e.tick);
        int hi = e.status & 0xf0;
        uint32_t key = ((uint32_t)(e.status & 0x0f) << 8) | e.d1;
        if (hi == 0x90 && e.d2) open[key].push_back(target);
        else if (hi == 0x80 || (hi == 0x90 && !e.d2)) {
            auto& q = open[key];
            if (!q.empty()) { target = q.front(); q.erase(q.begin()); }
        }
        out.push_back({e.tick, e.status, e.d1, e.d2, target, t.index - 1});
    }
    return out;
}

std::vector<RoutedEvent> Project::playbackEvents() const {
    bool solo = false;
    for (auto& t : tracks) solo = solo || t.solo;
    std::vector<RoutedEvent> out;
    for (auto& t : tracks) {
        if (t.mute || (solo && !t.solo)) continue;
        for (auto& e : routed(t)) {
            if (e.target <= 0) continue;
            int hi = e.status & 0xf0;
            if (hi >= 0x80 && hi <= 0xe0) out.push_back(e);
        }
    }
    std::sort(out.begin(), out.end(), [](const RoutedEvent& a, const RoutedEvent& b) {
        if (a.tick != b.tick) return a.tick < b.tick;
        return a.track < b.track;
    });
    return out;
}

void Project::autoMap() {
    std::set<int> used;
    for (auto& t : tracks) {
        t.mute = t.solo = false;
        if (t.channels.count(10)) { t.target = 10; continue; }
        int chosen = 0;
        for (int ch : t.channels) if (ch >= 1 && ch <= 9 && !used.count(ch)) { chosen = ch; break; }
        if (!chosen) for (int ch = 1; ch <= 9; ++ch) if (!used.count(ch)) { chosen = ch; break; }
        t.target = chosen;
        if (chosen) used.insert(chosen);
    }
}

void Project::buildClips() {
    for (auto& t : tracks) {
        t.clips.clear();
        std::map<uint32_t, std::vector<uint32_t>> open;
        std::vector<NoteSpan> spans;
        for (auto& e : t.events) {
            int hi = e.status & 0xf0;
            uint32_t key = ((uint32_t)(e.status & 0x0f) << 8) | e.d1;
            if (hi == 0x90 && e.d2) open[key].push_back(e.tick);
            else if (hi == 0x80 || (hi == 0x90 && !e.d2)) {
                auto& q = open[key];
                if (!q.empty()) {
                    uint32_t s = q.front(); q.erase(q.begin());
                    spans.push_back({s, std::max(e.tick, s + 1), (uint8_t)e.d1});
                }
            }
        }
        for (auto& kv : open)
            for (uint32_t s : kv.second)
                spans.push_back({s, std::max(s + tpb / 2, s + 1), (uint8_t)(kv.first & 0xff)});
        std::sort(spans.begin(), spans.end(), [](const NoteSpan& a, const NoteSpan& b) {
            return a.start < b.start;
        });
        if (spans.empty()) continue;
        Clip cur;
        cur.start = spans[0].start; cur.end = spans[0].end; cur.notes.push_back(spans[0]);
        for (size_t i = 1; i < spans.size(); ++i) {
            if (spans[i].start > cur.end + (uint32_t)tpb * 4) {
                t.clips.push_back(cur);
                cur = Clip();
                cur.start = spans[i].start;
            }
            cur.end = std::max(cur.end, spans[i].end);
            cur.notes.push_back(spans[i]);
        }
        t.clips.push_back(cur);
    }
}

double Project::secondsAt(uint32_t tick) const {
    double t = 0.0;
    uint32_t last = 0, tempo = 500000;
    for (auto& e : tempos) {
        if (e.first > tick) break;
        t += (double)(e.first - last) * (double)tempo / 1e6 / (double)tpb;
        last = e.first; tempo = e.second;
    }
    t += (double)(tick - last) * (double)tempo / 1e6 / (double)tpb;
    return t;
}

double Project::duration() const { return secondsAt(maxTick()); }

uint32_t Project::maxTick() const {
    uint32_t m = tpb * 4;
    for (auto& t : tracks) m = std::max(m, t.end);
    return m;
}

uint32_t Project::tickAt(double sec) const {
    uint32_t lo = 0, hi = maxTick();
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2;
        if (secondsAt(mid) < sec) lo = mid + 1; else hi = mid;
    }
    return lo;
}

double Project::bpm() const {
    return 60e6 / (double)(tempos.empty() ? 500000 : tempos[0].second);
}

bool Project::save(const std::string& p, std::string& err) const {
    std::vector<uint8_t> out;
    auto wr = [&](const void* ptr, size_t n) {
        const uint8_t* b = (const uint8_t*)ptr;
        out.insert(out.end(), b, b + n);
    };
    wr("MThd", 4); wr32(out, 6); wr16(out, 1);
    wr16(out, (uint16_t)(tracks.size() + 1)); wr16(out, tpb);
    {
        std::vector<uint8_t> body;
        uint32_t last = 0;
        for (auto& e : tempos) {
            wrvlq(body, e.first - last); last = e.first;
            body.push_back(0xff); body.push_back(0x51); body.push_back(3);
            body.push_back((uint8_t)(e.second >> 16));
            body.push_back((uint8_t)(e.second >> 8));
            body.push_back((uint8_t)e.second);
        }
        wrvlq(body, 0); body.push_back(0xff); body.push_back(0x2f); body.push_back(0);
        wr("MTrk", 4); wr32(out, (uint32_t)body.size());
        out.insert(out.end(), body.begin(), body.end());
    }
    for (auto& t : tracks) {
        std::vector<uint8_t> body;
        wrvlq(body, 0); body.push_back(0xff); body.push_back(0x03);
        wrvlq(body, (uint32_t)t.name.size());
        body.insert(body.end(), t.name.begin(), t.name.end());
        uint32_t last = 0;
        int tgt0 = targetAt(t, 0);
        if (t.program >= 0 && tgt0 > 0) {
            body.push_back((uint8_t)(0xc0 | (tgt0 - 1)));
            body.push_back((uint8_t)(t.program & 0x7f));
        }
        for (auto& e : routed(t)) {
            if (e.target <= 0 || e.tick < last) continue;
            if (t.program >= 0 && (e.status & 0xf0) == 0xc0) continue;
            uint8_t status = (uint8_t)((e.status & 0xf0) | (e.target - 1));
            wrvlq(body, e.tick - last); last = e.tick;
            body.push_back(status);
            body.push_back(e.d1);
            if ((e.status & 0xf0) != 0xc0 && (e.status & 0xf0) != 0xd0)
                body.push_back(e.d2);
        }
        wrvlq(body, 0); body.push_back(0xff); body.push_back(0x2f); body.push_back(0);
        wr("MTrk", 4); wr32(out, (uint32_t)body.size());
        out.insert(out.end(), body.begin(), body.end());
    }
    std::ofstream f(p, std::ios::binary);
    if (!f) { err = "cannot write file"; return false; }
    f.write((const char*)out.data(), (std::streamsize)out.size());
    if (!f) { err = "write failed"; return false; }
    return true;
}
