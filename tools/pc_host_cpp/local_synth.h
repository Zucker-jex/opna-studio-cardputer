#pragma once
#include <cstdint>
#include <functional>
#include <string>

/* Local OPNA preview: firmware patches + OPNA core + waveOut. */
class LocalSynth {
public:
    LocalSynth();
    ~LocalSynth();
    bool start();
    void stop();
    bool running() const;
    void push(uint8_t status, uint8_t d1, uint8_t d2);

    bool loadPmd(const std::string& path, std::string& err);
    void unloadPmd();
    bool startPmd();
    bool restartPmd();
    void pausePmd(bool paused);
    void stopPmd();
    bool pmdLoaded() const;
    std::string pmdTitle() const;
    void pmdLevels(uint8_t out[22]) const;
    using RegSink = std::function<void(uint8_t addr, uint8_t data, uint32_t frame)>;
    void setPmdRegSink(RegSink sink);
    void setPmdMute(bool mute);

private:
    struct Impl;
    Impl* impl;
};
