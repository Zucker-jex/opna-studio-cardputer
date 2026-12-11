#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <set>
#include <map>

struct MidiEvent {
    uint32_t tick = 0;
    uint8_t status = 0, d1 = 0, d2 = 0;
};

struct NoteSpan { uint32_t start = 0, end = 0; uint8_t note = 0; };
struct Clip { uint32_t start = 0, end = 0; std::vector<NoteSpan> notes; };
struct Override { uint32_t start = 0, end = 0; int target = 0; };

struct Track {
    int index = 0;
    std::string name;
    std::vector<MidiEvent> events;
    std::set<int> channels;
    int notes = 0;
    uint32_t end = 0;
    int target = 0;
    int program = -1;   /* -1 = use program changes in the file */
    bool mute = false, solo = false;
    std::vector<Clip> clips;
    std::vector<Override> overrides;
};

struct RoutedEvent {
    uint32_t tick = 0;
    uint8_t status = 0, d1 = 0, d2 = 0;
    int target = 0;
    int track = -1;
};

struct Project {
    uint16_t tpb = 480;
    std::vector<std::pair<uint32_t, uint32_t>> tempos;
    std::vector<Track> tracks;
    std::string path;

    bool load(const std::string& path, std::string& error);
    bool save(const std::string& path, std::string& error) const;
    void autoMap();
    void buildClips();

    int targetAt(const Track& t, uint32_t tick) const;
    std::vector<RoutedEvent> routed(const Track& t) const;
    std::vector<RoutedEvent> playbackEvents() const;
    double secondsAt(uint32_t tick) const;
    uint32_t tickAt(double sec) const;
    double duration() const;
    uint32_t maxTick() const;
    double bpm() const;
};
