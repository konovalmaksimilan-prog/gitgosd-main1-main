#include "session_api.h"

#include "sha256.h"

#include <Windows.h>
#include <winhttp.h>

#include <cstdlib>
#include <string>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "advapi32.lib")

namespace SessionApi {
namespace {

constexpr std::size_t kMaxModule = 20u * 1024u * 1024u;
constexpr DWORD kJsonCap = 8192;

struct Inet {
    HINTERNET handle = nullptr;
    explicit Inet(HINTERNET value) : handle(value) {}
    ~Inet() {
        if (handle)
            WinHttpCloseHandle(handle);
    }
    Inet(const Inet&) = delete;
    Inet& operator=(const Inet&) = delete;
};

std::wstring widen(const std::string& text) {
    if (text.empty())
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (n <= 0)
        return {};
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), n);
    return out;
}

std::string narrow(const std::wstring& text) {
    if (text.empty())
        return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0)
        return {};
    std::string out(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), n, nullptr, nullptr);
    return out;
}

struct Endpoint {
    std::wstring host;
    INTERNET_PORT port = INTERNET_DEFAULT_HTTPS_PORT;
    std::string label;
    std::string code;
};

// api.larphop.su, each byte XOR 0xA5, so the address is not a readable line in the exe.
Endpoint endpoint() {
    static const unsigned char scrambled[] = {
        0xC4, 0xD5, 0xCC, 0x8B, 0xC9, 0xC4, 0xD7, 0xD5, 0xCD, 0xCA, 0xD5, 0x8B, 0xD6, 0xD0
    };
    Endpoint out;
    std::string host(sizeof(scrambled), '\0');
    for (std::size_t i = 0; i < sizeof(scrambled); ++i)
        host[i] = static_cast<char>(scrambled[i] ^ 0xA5);
    out.host = widen(host);
    out.label = host;
    return out;
}

std::string json_escape(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (unsigned char ch : text) {
        if (ch == '"' || ch == '\\') {
            out.push_back('\\');
            out.push_back(static_cast<char>(ch));
        } else if (ch >= 0x20) {
            out.push_back(static_cast<char>(ch));
        }
    }
    return out;
}

std::string machine_guid() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Cryptography", 0, KEY_READ | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS)
        return "none";
    wchar_t buf[80]{};
    DWORD bytes = sizeof(buf);
    const LSTATUS st = RegGetValueW(key, nullptr, L"MachineGuid", RRF_RT_REG_SZ, nullptr, buf, &bytes);
    RegCloseKey(key);
    if (st != ERROR_SUCCESS)
        return "none";
    const std::string guid = narrow(buf);
    return guid.empty() ? std::string("none") : guid;
}

std::size_t json_value_at(const std::string& json, const char* key) {
    const std::string pat = std::string("\"") + key + "\"";
    const auto found = json.find(pat);
    if (found == std::string::npos)
        return std::string::npos;
    std::size_t at = found + pat.size();
    while (at < json.size() && (json[at] == ' ' || json[at] == '\t' || json[at] == '\r' || json[at] == '\n'))
        ++at;
    if (at >= json.size() || json[at] != ':')
        return std::string::npos;
    ++at;
    while (at < json.size() && (json[at] == ' ' || json[at] == '\t' || json[at] == '\r' || json[at] == '\n'))
        ++at;
    return at;
}

bool json_string(const std::string& json, const char* key, std::string& value) {
    const std::size_t at = json_value_at(json, key);
    if (at == std::string::npos || at >= json.size() || json[at] != '"')
        return false;
    value.clear();
    for (std::size_t i = at + 1; i < json.size(); ++i) {
        if (json[i] == '"')
            return true;
        if (json[i] == '\\' && i + 1 < json.size()) {
            value.push_back(json[++i]);
            continue;
        }
        value.push_back(json[i]);
    }
    return false;
}

bool json_bool(const std::string& json, const char* key, bool& value) {
    const std::size_t at = json_value_at(json, key);
    if (at == std::string::npos)
        return false;
    const std::string rest = json.substr(at);
    if (rest.rfind("true", 0) == 0) {
        value = true;
        return true;
    }
    if (rest.rfind("false", 0) == 0) {
        value = false;
        return true;
    }
    return false;
}

bool json_ll(const std::string& json, const char* key, long long& value) {
    const std::size_t at = json_value_at(json, key);
    if (at == std::string::npos || at >= json.size())
        return false;
    char* end = nullptr;
    const long long parsed = std::strtoll(json.c_str() + at, &end, 10);
    if (end == json.c_str() + at)
        return false;
    value = parsed;
    return true;
}

struct Reply {
    DWORD status = 0;
    std::string body;
    std::vector<std::uint8_t> bytes;
    std::string sha;
    std::string code;
};

Reply request(const std::wstring& method, const std::wstring& path, const std::string& body, const std::string& token, bool binary) {
    Reply reply;
    const Endpoint gate = endpoint();
    if (!gate.code.empty()) {
        reply.code = gate.code;
        return reply;
    }

    Inet session(nullptr);
#ifdef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
    session.handle = WinHttpOpen(L"larphop/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
#endif
    if (!session.handle)
        session.handle = WinHttpOpen(L"larphop/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.handle) {
        reply.code = "network";
        return reply;
    }
    WinHttpSetTimeouts(session.handle, 4000, 4000, 15000, 20000);

    Inet connect(WinHttpConnect(session.handle, gate.host.c_str(), gate.port, 0));
    if (!connect.handle) {
        reply.code = "network";
        return reply;
    }
    Inet http(WinHttpOpenRequest(connect.handle, method.c_str(), path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    if (!http.handle) {
        reply.code = "network";
        return reply;
    }

    std::wstring headers = L"Accept: application/json\r\n";
    if (!body.empty())
        headers += L"Content-Type: application/json\r\n";
    if (!token.empty())
        headers += L"Authorization: Bearer " + widen(token) + L"\r\n";

    const BOOL sent = WinHttpSendRequest(
        http.handle,
        headers.c_str(),
        static_cast<DWORD>(-1),
        body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
        static_cast<DWORD>(body.size()),
        static_cast<DWORD>(body.size()),
        0);
    if (!sent || !WinHttpReceiveResponse(http.handle, nullptr)) {
        reply.code = "network";
        return reply;
    }

    DWORD status = 0;
    DWORD statusBytes = sizeof(status);
    if (!WinHttpQueryHeaders(http.handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusBytes, WINHTTP_NO_HEADER_INDEX)) {
        reply.code = "network";
        return reply;
    }
    reply.status = status;

    wchar_t sha[80]{};
    DWORD shaBytes = sizeof(sha);
    if (WinHttpQueryHeaders(http.handle, WINHTTP_QUERY_CUSTOM, L"X-Module-Sha256", sha, &shaBytes, WINHTTP_NO_HEADER_INDEX))
        reply.sha = narrow(sha);

    std::vector<std::uint8_t> raw;
    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(http.handle, &avail)) {
            reply.code = "network";
            return reply;
        }
        if (avail == 0)
            break;
        if (raw.size() + avail > (binary ? kMaxModule : kJsonCap)) {
            reply.code = "too_big";
            return reply;
        }
        const std::size_t at = raw.size();
        raw.resize(at + avail);
        DWORD got = 0;
        if (!WinHttpReadData(http.handle, raw.data() + at, avail, &got)) {
            reply.code = "network";
            return reply;
        }
        raw.resize(at + got);
        if (got == 0)
            break;
    }

    if (binary) {
        reply.bytes = std::move(raw);
        return reply;
    }
    reply.body.assign(reinterpret_cast<const char*>(raw.data()), raw.size());
    return reply;
}

Result from_json(const Reply& reply) {
    Result result;
    if (!reply.code.empty()) {
        result.code = reply.code;
        return result;
    }
    json_string(reply.body, "error", result.code);
    json_bool(reply.body, "created", result.created);
    json_string(reply.body, "token", result.token);
    json_string(reply.body, "name", result.name);
    json_string(reply.body, "product", result.product);
    json_ll(reply.body, "until", result.until);
    bool ok = false;
    if (!json_bool(reply.body, "ok", ok) || !ok || reply.status != 200) {
        if (result.code.empty())
            result.code = reply.status == 0 ? "network" : "rejected";
        return result;
    }
    result.ok = true;
    return result;
}

} // namespace

std::string HostLabel() {
    return {};
}

Result Register(const std::string& name, const std::string& password) {
    const std::string body = std::string("{\"name\":\"") + json_escape(name) + "\",\"password\":\"" + json_escape(password) + "\"}";
    return from_json(request(L"POST", L"/v1/register", body, {}, false));
}

Result Login(const std::string& name, const std::string& password) {
    const std::string body = std::string("{\"name\":\"") + json_escape(name) + "\",\"password\":\"" + json_escape(password) +
                             "\",\"hwid\":\"" + json_escape(machine_guid()) + "\"}";
    return from_json(request(L"POST", L"/v1/login", body, {}, false));
}

Result Heartbeat(const std::string& token) {
    return from_json(request(L"POST", L"/v1/heartbeat", "{}", token, false));
}

Result DownloadModule(const std::string& token) {
    Result result;
    const Reply reply = request(L"GET", L"/v1/module", {}, token, true);
    if (!reply.code.empty()) {
        result.code = reply.code;
        return result;
    }
    if (reply.status != 200) {
        result.code = "unauthorized";
        const std::string text(reply.bytes.begin(), reply.bytes.end());
        std::string code;
        if (json_string(text, "error", code) && !code.empty())
            result.code = code;
        return result;
    }
    if (reply.sha.empty()) {
        result.code = "bad_hash";
        return result;
    }
    char hex[65]{};
    sha256_hex(reply.bytes.data(), reply.bytes.size(), hex);
    if (_stricmp(hex, reply.sha.c_str()) != 0) {
        result.code = "bad_hash";
        return result;
    }
    result.ok = true;
    result.bytes = reply.bytes;
    return result;
}

} // namespace SessionApi
