// NativeBoy Studio - tiny local web server (see web_server.h)
#include "web_server.h"
#include <atomic>
#include <cstring>
#include <mutex>
#include <thread>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
#define NB_BAD_SOCK INVALID_SOCKET
static void close_sock(sock_t s) { closesocket(s); }
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sock_t;
#define NB_BAD_SOCK (-1)
static void close_sock(sock_t s) { close(s); }
#endif
#include "../common/platform.h"
#include <algorithm>

namespace {
std::mutex mu;
std::string root;                 // folder being served
sock_t listener = NB_BAD_SOCK;
int port = 0;
std::atomic<bool> running{false};

const char* mime(const std::string& f) {
    auto ends = [&](const char* e) { const size_t n = strlen(e); return f.size() >= n && f.compare(f.size() - n, n, e) == 0; };
    if (ends(".html")) return "text/html; charset=utf-8";
    if (ends(".js")) return "text/javascript";
    if (ends(".wasm")) return "application/wasm";          // (needed for the browser to compile it while it downloads)
    if (ends(".ttf")) return "font/ttf";
    if (ends(".png")) return "image/png";
    if (ends(".css")) return "text/css";
    return "application/octet-stream";
}

void send_all(sock_t c, const std::string& s) {
    size_t off = 0;
    while (off < s.size()) {
        const int n = send(c, s.data() + off, (int)std::min<size_t>(s.size() - off, 1 << 20), 0);
        if (n <= 0) return;
        off += (size_t)n;
    }
}

void serve_one(sock_t c) {
    std::string req;
    char buf[4096];
    while (req.find("\r\n\r\n") == std::string::npos && req.size() < 65536) {
        const int n = recv(c, buf, sizeof buf, 0);
        if (n <= 0) break;
        req.append(buf, n);
    }
    std::string path = "/";
    if (req.compare(0, 4, "GET ") == 0) {
        const size_t e = req.find(' ', 4);
        path = req.substr(4, e == std::string::npos ? std::string::npos : e - 4);
    }
    path = path.substr(0, path.find('?'));
    if (path == "/" || path.empty()) path = "/index.html";
    std::string base;
    { std::lock_guard<std::mutex> lk(mu); base = root; }
    std::string body, head;
    // only plain names inside the folder (no ".." and no sub-folders)
    const std::string name = path.substr(1);
    const bool ok_name = !name.empty() && name.find("..") == std::string::npos && name.find('/') == std::string::npos && name.find('\\') == std::string::npos;
    if (ok_name && plat::read_text(plat::join(base, name), body)) {
        head = "HTTP/1.1 200 OK\r\nContent-Type: " + std::string(mime(name)) + "\r\nContent-Length: " + std::to_string(body.size()) +
               "\r\nCache-Control: no-cache\r\nConnection: close\r\n\r\n";
    } else {
        body = "Arquivo não encontrado";
        head = "HTTP/1.1 404 Not Found\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: " + std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n";
    }
    send_all(c, head);
    send_all(c, body);
    close_sock(c);
}
}  // namespace

std::string web_serve(const std::string& folder, std::string& err) {
    { std::lock_guard<std::mutex> lk(mu); root = folder; }
    if (running) return "http://127.0.0.1:" + std::to_string(port) + "/";
#ifdef _WIN32
    WSADATA wd; WSAStartup(MAKEWORD(2, 2), &wd);
#endif
    listener = socket(AF_INET, SOCK_STREAM, 0);
    if (listener == NB_BAD_SOCK) { err = "Não foi possível abrir o servidor local."; return ""; }
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);              // (only this computer can open it)
    bool bound = false;
    for (int p = 8642; p < 8700 && !bound; p++) {
        a.sin_port = htons((unsigned short)p);
        if (bind(listener, (sockaddr*)&a, sizeof a) == 0) { port = p; bound = true; }
    }
    if (!bound || listen(listener, 16) != 0) { close_sock(listener); listener = NB_BAD_SOCK; err = "Não foi possível abrir o servidor local (portas 8642 a 8699 ocupadas)."; return ""; }
    running = true;
    std::thread([] {
        while (running) {
            sock_t c = accept(listener, nullptr, nullptr);
            if (c == NB_BAD_SOCK) { if (!running) break; continue; }
            std::thread(serve_one, c).detach();
        }
    }).detach();
    return "http://127.0.0.1:" + std::to_string(port) + "/";
}

void web_stop() {
    if (!running) return;
    running = false;
    close_sock(listener);
    listener = NB_BAD_SOCK;
}
