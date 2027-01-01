#pragma once

#include <cstdint>
#include <string>
#include <vector>

// HTTPS client for the gate in server/gate.py.
// The host is compiled into the program. There is no server.txt.
// The module bytes are returned in memory. This file does not write them.

namespace SessionApi {

struct Result {
    bool ok = false;
    bool created = false;
    std::string code;
    std::string token;
    std::string name;
    std::string product;
    long long until = 0;
    std::vector<std::uint8_t> bytes;
};

Result Register(const std::string& name, const std::string& password);
Result Login(const std::string& name, const std::string& password);
Result Heartbeat(const std::string& token);
Result DownloadModule(const std::string& token);

// Always empty. The window must not show the server address.
std::string HostLabel();

} // namespace SessionApi
