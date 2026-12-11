#pragma once
#include <cstdint>

/* Local OPNA preview: firmware patches + OPNA core + waveOut. */
class LocalSynth {
public:
    LocalSynth();
    ~LocalSynth();
    bool start();
    void stop();
    bool running() const;
    void push(uint8_t status, uint8_t d1, uint8_t d2);

private:
    struct Impl;
    Impl* impl;
};
