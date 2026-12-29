#include "platform/nvs_store.h"

#include "nvs.h"
#include "platform/hal.h"

NvsStore::NvsStore(const char* name, bool read_only) {
    nvs_handle_t handle = 0;
    open_ = nvs_open(name, read_only ? NVS_READONLY : NVS_READWRITE, &handle) == ESP_OK;
    handle_ = handle;
    if (!open_ && !read_only) log_fmt("ERROR: NVS namespace %s did not open for writing\n", name);
}

bool NvsStore::close() {
    if (!open_) return false;
    if (dirty_ && nvs_commit((nvs_handle_t)handle_) != ESP_OK) ok_ = false;
    nvs_close((nvs_handle_t)handle_);
    open_ = false;
    dirty_ = false;
    if (!ok_) log_line("ERROR: a setting could not be written to flash");
    return ok_;
}

uint8_t NvsStore::getUChar(const char* key, uint8_t fallback) const {
    uint8_t value = fallback;
    if (open_) nvs_get_u8((nvs_handle_t)handle_, key, &value);
    return value;
}

uint32_t NvsStore::getUInt(const char* key, uint32_t fallback) const {
    uint32_t value = fallback;
    if (open_) nvs_get_u32((nvs_handle_t)handle_, key, &value);
    return value;
}

void NvsStore::putUChar(const char* key, uint8_t value) {
    if (!open_ || nvs_set_u8((nvs_handle_t)handle_, key, value) != ESP_OK) ok_ = false;
    dirty_ = true;
}

void NvsStore::putUInt(const char* key, uint32_t value) {
    if (!open_ || nvs_set_u32((nvs_handle_t)handle_, key, value) != ESP_OK) ok_ = false;
    dirty_ = true;
}
