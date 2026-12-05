// dlog.h - logging to logcat + in-memory ring buffer (shown on screen) + file (survives native crashes).
#pragma once
#include <string>

namespace bd {
void logInit(const char* dir);                 // call once; rotates last_log.txt -> prev_log.txt
void logf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void logLine(const std::string& s);            // multi-line allowed
std::string logTail(int maxLines);             // newest lines, joined with \n
std::string logAll();
}  // namespace bd
