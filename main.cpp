#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "advapi32.lib")

// =========================================================================
// PENGATURAN UTAMA LATINUS STREET GANGS (Ganti nama aset logo di sini)
// =========================================================================
static const char* APPLICATION_ID   = "1580560561131749560";
static const char* LARGE_IMAGE_KEY  = "logo_latinus";   // Nama aset logo utama di Developer Portal
static const char* LARGE_IMAGE_TEXT = "Latinus Street GangS";
static const char* SMALL_IMAGE_KEY  = "logo_discord";   // Nama aset ikon kecil di Developer Portal
static const char* SMALL_IMAGE_TEXT = "Join Discord Latinus Street GangS";

static const char* BUTTON_LABEL     = "Join Discord | Latinus";
static const char* BUTTON_URL       = "https://discord.gg/FRdNY53Jv";
// =========================================================================

static std::atomic<bool> g_running(true);

struct SampSession {
    bool isSamp = false;
    std::string icName;
    std::string host;
    uint16_t port = 7777;
};

static std::string ReadSampRegistryPlayerName() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\SAMP", 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return "";
    }
    char nameBuf[64] = {};
    DWORD bufSize = sizeof(nameBuf);
    DWORD type = 0;
    std::string result;
    if (RegQueryValueExA(hKey, "PlayerName", nullptr, &type,
                         reinterpret_cast<LPBYTE>(nameBuf), &bufSize) == ERROR_SUCCESS &&
        (type == REG_SZ || type == REG_EXPAND_SZ) && bufSize > 1) {
        nameBuf[sizeof(nameBuf) - 1] = '\0';
        result = nameBuf;
    }
    RegCloseKey(hKey);
    return result;
}

static std::vector<std::string> ParseCommandLineArgs(const char* cmdLine) {
    std::vector<std::string> args;
    if (!cmdLine) return args;

    const char* p = cmdLine;
    while (*p) {
        while (*p && std::isspace(static_cast<unsigned char>(*p))) {
            ++p;
        }
        if (!*p) break;

        std::string token;
        if (*p == '"') {
            ++p;
            while (*p && *p != '"') {
                token.push_back(*p++);
            }
            if (*p == '"') ++p;
        } else {
            while (*p && !std::isspace(static_cast<unsigned char>(*p))) {
                token.push_back(*p++);
            }
        }
        args.push_back(token);
    }
    return args;
}

static SampSession DetectSampSession() {
    SampSession session;
    std::vector<std::string> args = ParseCommandLineArgs(GetCommandLineA());

    for (size_t i = 1; i < args.size(); ++i) {
        if (args[i] == "-c") {
            session.isSamp = true;
        } else if (args[i] == "-n" && i + 1 < args.size()) {
            session.icName = args[++i];
            session.isSamp = true;
        } else if (args[i] == "-h" && i + 1 < args.size()) {
            session.host = args[++i];
            session.isSamp = true;
        } else if (args[i] == "-p" && i + 1 < args.size()) {
            int p = std::atoi(args[++i].c_str());
            if (p > 0 && p <= 65535) {
                session.port = static_cast<uint16_t>(p);
            }
        }
    }

    if (!session.isSamp && GetModuleHandleA("samp.dll") != nullptr) {
        session.isSamp = true;
    }
    if (session.isSamp && session.icName.empty()) {
        session.icName = ReadSampRegistryPlayerName();
    }

    return session;
}

static std::string CleanServerName(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());

    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '{' && i + 7 < raw.size() && raw[i + 7] == '}') {
            bool isHex = true;
            for (size_t j = 1; j <= 6; ++j) {
                if (!std::isxdigit(static_cast<unsigned char>(raw[i + j]))) {
                    isHex = false;
                    break;
                }
            }
            if (isHex) {
                i += 7;
                continue;
            }
        }
        unsigned char c = static_cast<unsigned char>(raw[i]);
        if (c >= 0x20 && c != 0x7F) {
            out.push_back(raw[i]);
        }
    }

    size_t start = out.find_first_not_of(' ');
    if (start == std::string::npos) return "";
    size_t end = out.find_last_not_of(' ');
    return out.substr(start, end - start + 1);
}

static std::string EscapeJson(const std::string& input) {
    std::string escaped;
    escaped.reserve(input.size() + 8);
    for (size_t i = 0; i < input.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(input[i]);
        if (c == '"') {
            escaped += "\\\"";
        } else if (c == '\\') {
            escaped += "\\\\";
        } else if (c >= 0x20 && c != 0x7F) {
            escaped.push_back(input[i]);
        }
    }
    return escaped;
}

static std::string QuerySampServerTitle(const std::string& host, uint16_t port) {
    if (host.empty()) return "";

    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        return "";
    }

    std::string result;
    addrinfo hints = {};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_protocol = IPPROTO_UDP;

    addrinfo* addrRes = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &addrRes) == 0 && addrRes != nullptr) {
        sockaddr_in destAddr = *reinterpret_cast<sockaddr_in*>(addrRes->ai_addr);
        destAddr.sin_port = htons(port);

        SOCKET sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (sock != INVALID_SOCKET) {
            DWORD timeoutMs = 1200;
            setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO,
                       reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));

            unsigned char packet[11];
            packet[0] = 'S';
            packet[1] = 'A';
            packet[2] = 'M';
            packet[3] = 'P';
            std::memcpy(&packet[4], &destAddr.sin_addr.s_addr, 4);
            packet[8] = static_cast<unsigned char>(port & 0xFF);
            packet[9] = static_cast<unsigned char>((port >> 8) & 0xFF);
            packet[10] = 'i';

            if (sendto(sock, reinterpret_cast<const char*>(packet), sizeof(packet), 0,
                       reinterpret_cast<sockaddr*>(&destAddr), sizeof(destAddr)) == sizeof(packet)) {
                char recvBuf[1024];
                sockaddr_in fromAddr = {};
                int fromLen = sizeof(fromAddr);
                int bytes = recvfrom(sock, recvBuf, sizeof(recvBuf), 0,
                                     reinterpret_cast<sockaddr*>(&fromAddr), &fromLen);

                if (bytes >= 20 && std::memcmp(recvBuf, "SAMP", 4) == 0 && recvBuf[10] == 'i') {
                    uint16_t players = 0;
                    uint16_t maxPlayers = 0;
                    uint32_t hostNameLen = 0;
                    std::memcpy(&players, &recvBuf[12], 2);
                    std::memcpy(&maxPlayers, &recvBuf[14], 2);
                    std::memcpy(&hostNameLen, &recvBuf[16], 4);

                    if (hostNameLen > 0 && 20 + hostNameLen <= static_cast<uint32_t>(bytes)) {
                        std::string rawName(&recvBuf[20], hostNameLen);
                        std::string cleanName = CleanServerName(rawName);
                        if (!cleanName.empty()) {
                            char formatted[256];
                            snprintf(formatted, sizeof(formatted), "%s (%u/%u)",
                                     cleanName.c_str(), players, maxPlayers);
                            result = formatted;
                        }
                    }
                }
            }
            closesocket(sock);
        }
        freeaddrinfo(addrRes);
    }

    WSACleanup();
    return result;
}

static HANDLE OpenDiscordPipe() {
    char pipeName[64];
    for (int i = 0; i < 10; ++i) {
        snprintf(pipeName, sizeof(pipeName), "\\\\.\\pipe\\discord-ipc-%d", i);
        HANDLE pipe = CreateFileA(
            pipeName,
            GENERIC_READ | GENERIC_WRITE,
            0,
            nullptr,
            OPEN_EXISTING,
            0,
            nullptr
        );
        if (pipe != INVALID_HANDLE_VALUE) {
            return pipe;
        }
    }
    return INVALID_HANDLE_VALUE;
}

static bool SendFrame(HANDLE pipe, uint32_t opcode, const std::string& payload) {
    uint32_t header[2] = { opcode, static_cast<uint32_t>(payload.size()) };
    DWORD written = 0;

    if (!WriteFile(pipe, header, sizeof(header), &written, nullptr) || written != sizeof(header)) {
        return false;
    }
    if (!payload.empty()) {
        if (!WriteFile(pipe, payload.data(), static_cast<DWORD>(payload.size()), &written, nullptr) ||
            written != payload.size()) {
            return false;
        }
    }
    return true;
}

static bool ReadExact(HANDLE pipe, void* buffer, DWORD size) {
    char* ptr = static_cast<char*>(buffer);
    DWORD total = 0;
    while (total < size) {
        DWORD bytesRead = 0;
        if (!ReadFile(pipe, ptr + total, size - total, &bytesRead, nullptr) || bytesRead == 0) {
            return false;
        }
        total += bytesRead;
    }
    return true;
}

static bool DrainFrames(HANDLE pipe, bool* gotFrame = nullptr) {
    DWORD avail = 0;
    while (PeekNamedPipe(pipe, nullptr, 0, nullptr, &avail, nullptr)) {
        if (avail < 8) {
            return true;
        }
        uint32_t header[2];
        if (!ReadExact(pipe, header, sizeof(header))) {
            return false;
        }
        uint32_t opcode = header[0];
        uint32_t length = header[1];
        if (length > 65536) {
            return false;
        }
        std::string body(length, '\0');
        if (length > 0 && !ReadExact(pipe, &body[0], length)) {
            return false;
        }
        if (gotFrame) {
            *gotFrame = true;
        }
        if (opcode == 2) {
            return false;
        }
        if (opcode == 3) {
            if (!SendFrame(pipe, 4, body)) {
                return false;
            }
        }
    }
    return false;
}

static bool SendPresence(HANDLE pipe, int64_t startTime, int nonce,
                         const std::string& details, const std::string& state) {
    std::string safeDetails = EscapeJson(details);
    std::string safeState   = EscapeJson(state);

    char activityJson[2048];
    snprintf(
        activityJson,
        sizeof(activityJson),
        "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":%lu,\"activity\":{"
        "\"details\":\"%s\","
        "\"state\":\"%s\","
        "\"timestamps\":{\"start\":%lld},"
        "\"assets\":{"
        "\"large_image\":\"%s\","
        "\"large_text\":\"%s\","
        "\"small_image\":\"%s\","
        "\"small_text\":\"%s\""
        "},"
        "\"buttons\":["
        "{\"label\":\"%s\",\"url\":\"%s\"}"
        "]"
        "}},\"nonce\":\"%d\"}",
        static_cast<unsigned long>(GetCurrentProcessId()),
        safeDetails.c_str(),
        safeState.c_str(),
        static_cast<long long>(startTime),
        LARGE_IMAGE_KEY,
        LARGE_IMAGE_TEXT,
        SMALL_IMAGE_KEY,
        SMALL_IMAGE_TEXT,
        BUTTON_LABEL,
        BUTTON_URL,
        nonce
    );
    return SendFrame(pipe, 1, activityJson);
}

static DWORD WINAPI RpcThread(LPVOID) {
    const int64_t startTime = static_cast<int64_t>(time(nullptr));
    Sleep(1500); // Beri waktu samp.dll termuat penuh saat game dibuka
    SampSession samp = DetectSampSession();

    std::string detailsText;
    std::string stateText;

    if (samp.isSamp) {
        std::string icDisplay = samp.icName.empty() ? "Member Latinus" : samp.icName;
        detailsText = "IC: " + icDisplay + " | Latinus Street GangS";

        std::string serverTitle = QuerySampServerTitle(samp.host, samp.port);
        if (!serverTitle.empty()) {
            stateText = "Server: " + serverTitle;
        } else if (!samp.host.empty()) {
            char addrBuf[128];
            snprintf(addrBuf, sizeof(addrBuf), "Server: %s:%u", samp.host.c_str(), samp.port);
            stateText = addrBuf;
        } else {
            stateText = "Playing SA-MP | Latinus Street GangS";
        }
    } else {
        detailsText = "Latinus Street GangS | Official";
        stateText   = "Cruising in San Andreas";
    }

    while (g_running.load()) {
        HANDLE pipe = OpenDiscordPipe();
        if (pipe == INVALID_HANDLE_VALUE) {
            Sleep(3000);
            continue;
        }

        std::string handshake = std::string("{\"v\":1,\"client_id\":\"") + APPLICATION_ID + "\"}";
        if (!SendFrame(pipe, 0, handshake)) {
            CloseHandle(pipe);
            Sleep(3000);
            continue;
        }

        bool ready = false;
        for (int waitMs = 0; waitMs < 5000 && g_running.load(); waitMs += 100) {
            Sleep(100);
            if (!DrainFrames(pipe, &ready)) {
                break;
            }
            if (ready) {
                break;
            }
        }

        if (!ready) {
            CloseHandle(pipe);
            Sleep(3000);
            continue;
        }

        int nonce = 1;
        if (!SendPresence(pipe, startTime, nonce++, detailsText, stateText)) {
            CloseHandle(pipe);
            Sleep(3000);
            continue;
        }

        int elapsedSec = 0;
        while (g_running.load()) {
            Sleep(1000);
            if (!DrainFrames(pipe)) {
                break;
            }
            elapsedSec++;
            if (elapsedSec >= 30) {
                elapsedSec = 0;
                if (samp.isSamp && !samp.host.empty()) {
                    std::string updatedServer = QuerySampServerTitle(samp.host, samp.port);
                    if (!updatedServer.empty()) {
                        stateText = "Server: " + updatedServer;
                    }
                }
                if (!SendPresence(pipe, startTime, nonce++, detailsText, stateText)) {
                    break;
                }
            }
        }

        SendFrame(pipe, 2, "{}");
        CloseHandle(pipe);
    }

    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        HANDLE thread = CreateThread(nullptr, 0, RpcThread, nullptr, 0, nullptr);
        if (thread) {
            CloseHandle(thread);
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        g_running.store(false);
    }
    return TRUE;
}
