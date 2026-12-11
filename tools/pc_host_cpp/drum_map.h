#pragma once
#include <cstdint>

/* GM drum notes mapped onto the six physical OPNA rhythm voices.
   voice: 0 BD, 1 SD, 2 TOP, 3 HH, 4 TOM, 5 RIM */
struct DrumDef { uint8_t note; uint8_t voice; const char* name; };

static const DrumDef kDrumMap[] = {
    {35,0,"BD"}, {36,0,"BD"},
    {37,5,"RIM"}, {38,1,"SD"}, {39,1,"SD"}, {40,1,"SD"},
    {41,4,"TOM"}, {42,3,"HH"}, {43,4,"TOM"}, {44,3,"HH"},
    {45,4,"TOM"}, {46,3,"HH"}, {47,4,"TOM"}, {48,4,"TOM"},
    {49,2,"TOP"}, {50,4,"TOM"}, {51,2,"TOP"}, {52,2,"TOP"},
    {53,2,"TOP"}, {54,3,"HH"}, {55,2,"TOP"}, {56,5,"RIM"},
    {57,2,"TOP"}, {58,5,"RIM"}, {59,2,"TOP"},
    {60,4,"TOM"}, {61,4,"TOM"}, {62,4,"TOM"}, {63,4,"TOM"},
    {64,4,"TOM"}, {65,4,"TOM"}, {66,4,"TOM"}, {67,5,"RIM"},
    {68,5,"RIM"}, {69,3,"HH"}, {70,3,"HH"}, {71,5,"RIM"},
    {72,5,"RIM"}, {73,3,"HH"}, {74,3,"HH"}, {75,5,"RIM"},
    {76,5,"RIM"}, {77,5,"RIM"}, {78,4,"TOM"}, {79,4,"TOM"},
    {80,2,"TOP"}, {81,2,"TOP"},
};

static inline int drumVoiceForNote(int note) {
    for (const auto& d : kDrumMap) if (d.note == note) return d.voice;
    return -1;
}
static inline const char* drumNameForNote(int note) {
    for (const auto& d : kDrumMap) if (d.note == note) return d.name;
    return nullptr;
}
