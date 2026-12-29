#pragma once
inline int mdns_init() { return 0; }
inline int mdns_hostname_set(const char*) { return 0; }
inline int mdns_instance_name_set(const char*) { return 0; }
inline int mdns_service_add(const char*, const char*, const char*, int, void*, int) { return 0; }
