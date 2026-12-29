#pragma once
int xTaskCreate(void (*fn)(void*), const char*, int, void* arg, int, void*);
