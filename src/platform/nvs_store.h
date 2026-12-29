#pragma once

#include <cstddef>
#include <cstdint>

// One open NVS namespace. Closes itself; writes are committed together, once,
// by close() - each commit is a flash operation that stalls both cores.
class NvsStore {
public:
    NvsStore(const char* name, bool read_only);
    ~NvsStore() { close(); }
    NvsStore(const NvsStore&) = delete;
    NvsStore& operator=(const NvsStore&) = delete;

    bool isOpen() const { return open_; }
    // True when everything written since the open reached flash.
    bool close();

    uint8_t getUChar(const char* key, uint8_t fallback) const;
    uint32_t getUInt(const char* key, uint32_t fallback) const;
    void putUChar(const char* key, uint8_t value);
    void putUInt(const char* key, uint32_t value);

private:
    uint32_t handle_ = 0;
    bool open_ = false;
    bool dirty_ = false;
    bool ok_ = true;
};
