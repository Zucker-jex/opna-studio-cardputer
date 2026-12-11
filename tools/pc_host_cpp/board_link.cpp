#include "board_link.h"

#include <windows.h>

BoardLink::BoardLink() = default;
BoardLink::~BoardLink() { close(); }

bool BoardLink::open(const std::string& port) {
    close();
    std::string path = "\\\\.\\" + port;
    HANDLE h = CreateFileA(path.c_str(), GENERIC_WRITE, 0, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DCB dcb{};
    dcb.DCBlength = sizeof(dcb);
    if (!GetCommState(h, &dcb) || !BuildCommDCBA("baud=115200 parity=N data=8 stop=1", &dcb) ||
        !SetCommState(h, &dcb)) {
        CloseHandle(h);
        return false;
    }
    SetupComm(h, 4096, 4096);
    h_ = h;
    port_ = port;
    run_ = true;
    worker_ = std::thread([this]() { loop(); });
    return true;
}

void BoardLink::close() {
    run_ = false;
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
    if (h_) {
        CancelIoEx(h_, nullptr);
        CloseHandle(h_);
        h_ = nullptr;
    }
    std::lock_guard<std::mutex> lk(m_);
    q_.clear();
    port_.clear();
}

bool BoardLink::isOpen() const { return h_ != nullptr; }

void BoardLink::push(uint8_t type, const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> f;
    f.reserve(5 + payload.size());
    f.push_back(0xA5);
    f.push_back(0x5A);
    f.push_back(type);
    f.push_back((uint8_t)payload.size());
    uint8_t sum = type ^ (uint8_t)payload.size();
    for (uint8_t b : payload) { f.push_back(b); sum ^= b; }
    f.push_back(sum);
    {
        std::lock_guard<std::mutex> lk(m_);
        if (q_.size() < 4096) q_.push_back(std::move(f));
    }
    cv_.notify_one();
}

void BoardLink::start() { push(1, {}); }
void BoardLink::stop() { push(2, {}); }
void BoardLink::panic() { push(4, {}); }
void BoardLink::reg(uint8_t addr, uint8_t data, uint32_t frame) {
    push(3, {(uint8_t)(frame & 0xff), (uint8_t)((frame >> 8) & 0xff),
             (uint8_t)((frame >> 16) & 0xff), (uint8_t)((frame >> 24) & 0xff),
             addr, data});
}

void BoardLink::loop() {
    while (run_) {
        std::vector<uint8_t> f;
        {
            std::unique_lock<std::mutex> lk(m_);
            cv_.wait(lk, [this]() { return !run_ || !q_.empty(); });
            if (!run_) break;
            f = std::move(q_.front());
            q_.pop_front();
        }
        if (!h_) break;
        DWORD wrote = 0;
        if (!WriteFile(h_, f.data(), (DWORD)f.size(), &wrote, nullptr) || wrote != f.size()) {
            run_ = false;
            break;
        }
    }
}
