#include "midi_file.h"
#include <cstdio>
int main(int argc, char** argv) {
    if (argc < 2) return 2;
    Project p; std::string err;
    if (!p.load(argv[1], err)) { std::printf("load fail: %s\n", err.c_str()); return 1; }
    std::printf("tracks=%zu tpb=%u dur=%.3f bpm=%.1f\n", p.tracks.size(), p.tpb, p.duration(), p.bpm());
    for (auto& t : p.tracks) std::printf("  %02d %-12s ch=%zu target=%s clips=%zu\n", t.index, t.name.c_str(), t.channels.size(), std::to_string(t.target).c_str(), t.clips.size());
    if (!p.tracks.empty()) {
        p.tracks[0].overrides.push_back({0, (uint32_t)p.tpb * 2, 6});
        std::string out = "core_test_out.mid";
        if (!p.save(out, err)) { std::printf("save fail: %s\n", err.c_str()); return 1; }
        Project q;
        if (!q.load(out, err)) { std::printf("reload fail: %s\n", err.c_str()); return 1; }
        std::printf("saved/reloaded tracks=%zu first_target=%s\n", q.tracks.size(), std::to_string(q.tracks[0].target).c_str());
    }
    return 0;
}
