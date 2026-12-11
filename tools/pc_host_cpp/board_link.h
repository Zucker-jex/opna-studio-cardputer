#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

/* Scheme B: host OPNA register stream to the board over USB CDC. */
class BoardLink {
public:
    BoardLink();
    ~BoardLink();
    bool open(const std::string& port);
    void close();
    bool isOpen() const;
    std::string portName() const { return port_; }

    void start();
    void stop();
    void panic();
    void reg(uint8_t addr, uint8_t data, uint32_t frame);

private:
    void push(uint8_t type, const std::vector<uint8_t>& payload);
    void loop();
    HANDLE h_ = nullptr;
    std::string port_;
    std::atomic<bool> run_{false};
    std::thread worker_;
    std::mutex m_;
    std::condition_variable cv_;
    std::deque<std::vector<uint8_t>> q_;
};
