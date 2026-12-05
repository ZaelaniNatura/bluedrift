#include "dlog.h"

#include <android/log.h>

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <mutex>

namespace {
std::mutex g_mu;
std::deque<std::string> g_lines;
FILE* g_file = nullptr;
const size_t kMaxLines = 600;
std::chrono::steady_clock::time_point g_t0 = std::chrono::steady_clock::now();

void pushOne(const std::string& raw) {
    // Keep ASCII only so JNI NewStringUTF can never choke on odd driver log bytes.
    std::string s;
    s.reserve(raw.size() + 12);
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_t0).count();
    char head[32];
    std::snprintf(head, sizeof(head), "[%6.1f] ", secs);
    s += head;
    for (char c : raw) {
        unsigned char u = static_cast<unsigned char>(c);
        if (c == '\t') s += ' ';
        else if (u >= 32 && u < 127) s += c;
        else if (c != '\r') s += '?';
    }
    __android_log_print(ANDROID_LOG_INFO, "BlueDrift", "%s", s.c_str());
    std::lock_guard<std::mutex> lk(g_mu);
    g_lines.push_back(s);
    while (g_lines.size() > kMaxLines) g_lines.pop_front();
    if (g_file) {
        std::fputs(s.c_str(), g_file);
        std::fputc('\n', g_file);
        std::fflush(g_file);
    }
}
}  // namespace

namespace bd {

void logInit(const char* dir) {
    std::string d = dir ? dir : "";
    std::string last = d + "/last_log.txt";
    std::string prev = d + "/prev_log.txt";
    std::lock_guard<std::mutex> lk(g_mu);
    if (g_file) return;
    std::remove(prev.c_str());
    std::rename(last.c_str(), prev.c_str());
    g_file = std::fopen(last.c_str(), "w");
}

void logLine(const std::string& s) {
    size_t start = 0;
    while (start <= s.size()) {
        size_t nl = s.find('\n', start);
        if (nl == std::string::npos) nl = s.size();
        pushOne(s.substr(start, nl - start));
        start = nl + 1;
    }
}

void logf(const char* fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    logLine(std::string(buf));
}

std::string logTail(int maxLines) {
    std::lock_guard<std::mutex> lk(g_mu);
    size_t n = g_lines.size();
    size_t from = n > static_cast<size_t>(maxLines) ? n - static_cast<size_t>(maxLines) : 0;
    std::string out;
    for (size_t i = from; i < n; ++i) {
        out += g_lines[i];
        out += '\n';
    }
    return out;
}

std::string logAll() { return logTail(100000); }

}  // namespace bd
