// SPDX-License-Identifier: AGPL-3.0-only
#include "http_client.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <netdb.h>
#include <sstream>
#include <stdexcept>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

namespace comfy3d {
namespace {

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string trim_ws(std::string_view sv) {
    size_t a = 0;
    while (a < sv.size() && (sv[a] == ' ' || sv[a] == '\t' || sv[a] == '\r' || sv[a] == '\n')) ++a;
    size_t b = sv.size();
    while (b > a && (sv[b - 1] == ' ' || sv[b - 1] == '\t' || sv[b - 1] == '\r' || sv[b - 1] == '\n')) --b;
    return std::string(sv.substr(a, b - a));
}

std::string decode_chunked(const std::string& raw) {
    std::string out;
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t line_end = raw.find("\r\n", pos);
        if (line_end == std::string::npos) break;
        std::string size_str = raw.substr(pos, line_end - pos);
        size_t semi = size_str.find(';');
        if (semi != std::string::npos) size_str = size_str.substr(0, semi);
        size_t chunk_len = std::stoull(trim_ws(size_str), nullptr, 16);
        pos = line_end + 2;
        if (chunk_len == 0) break;
        if (pos + chunk_len > raw.size()) {
            throw std::runtime_error("Truncated HTTP chunked body");
        }
        out.append(raw, pos, chunk_len);
        pos += chunk_len + 2;
    }
    return out;
}

void write_all(int fd, const char* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, data + sent, len - sent, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            throw std::runtime_error(std::string("Socket send failed: ") + std::strerror(errno));
        }
        sent += static_cast<size_t>(n);
    }
}

} // namespace

ParsedUrl HttpClient::parse_http_url(std::string_view url) {
    constexpr std::string_view kHttpPrefix = "http://";
    if (url.substr(0, kHttpPrefix.size()) != kHttpPrefix) {
        throw std::invalid_argument("ComfyUI base_url must use plain http:// (got: " + std::string(url) + ")");
    }
    std::string_view rest = url.substr(kHttpPrefix.size());
    size_t slash = rest.find('/');
    std::string_view hostport = (slash == std::string_view::npos) ? rest : rest.substr(0, slash);
    std::string base_path = (slash == std::string_view::npos) ? "" : std::string(rest.substr(slash));
    while (!base_path.empty() && base_path.back() == '/') {
        base_path.pop_back();
    }

    ParsedUrl out;
    out.base_path = base_path;
    size_t colon = hostport.rfind(':');
    if (colon != std::string_view::npos) {
        out.host = std::string(hostport.substr(0, colon));
        out.port = std::stoi(std::string(hostport.substr(colon + 1)));
    } else {
        out.host = std::string(hostport);
        out.port = 80;
    }
    if (out.host.empty()) {
        throw std::invalid_argument("Empty host in URL: " + std::string(url));
    }
    return out;
}

std::string HttpClient::url_encode(std::string_view value) {
    std::string out;
    out.reserve(value.size() * 3);
    for (unsigned char c : value) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            char buf[4];
            std::snprintf(buf, sizeof(buf), "%%%02X", static_cast<unsigned int>(c));
            out += buf;
        }
    }
    return out;
}

HttpClient::HttpClient(std::string base_url, int timeout_sec)
    : url_(parse_http_url(base_url)), timeout_sec_(timeout_sec) {}

HttpResponse HttpClient::get(const std::string& path_and_query) const {
    return send_request("GET", path_and_query, {}, "");
}

HttpResponse HttpClient::post_json(const std::string& path, const std::string& json_body) const {
    return send_request("POST", path, {{"Content-Type", "application/json"}}, json_body);
}

HttpResponse HttpClient::post_multipart_file(
    const std::string& path,
    const std::string& field_name,
    const std::string& filename,
    const std::string& content_type,
    const std::string& file_bytes,
    const std::vector<std::pair<std::string, std::string>>& extra_fields
) const {
    const std::string boundary = "----Comfy3DAutoHarnessBoundary9f4e2a1b";
    std::string body;
    for (const auto& [k, v] : extra_fields) {
        body += "--" + boundary + "\r\n";
        body += "Content-Disposition: form-data; name=\"" + k + "\"\r\n\r\n";
        body += v + "\r\n";
    }
    body += "--" + boundary + "\r\n";
    body += "Content-Disposition: form-data; name=\"" + field_name + "\"; filename=\"" + filename + "\"\r\n";
    body += "Content-Type: " + content_type + "\r\n\r\n";
    body += file_bytes;
    body += "\r\n--" + boundary + "--\r\n";

    return send_request(
        "POST",
        path,
        {{"Content-Type", "multipart/form-data; boundary=" + boundary}},
        body
    );
}

HttpResponse HttpClient::send_request(
    const std::string& method,
    const std::string& path_and_query,
    const std::vector<std::pair<std::string, std::string>>& headers,
    const std::string& body
) const {
    struct addrinfo hints {};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    struct addrinfo* res = nullptr;
    std::string port_str = std::to_string(url_.port);
    int gai = getaddrinfo(url_.host.c_str(), port_str.c_str(), &hints, &res);
    if (gai != 0) {
        throw std::runtime_error(std::string("DNS resolution failed: ") + gai_strerror(gai));
    }

    int sock = -1;
    for (struct addrinfo* p = res; p != nullptr; p = p->ai_next) {
        sock = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (sock < 0) continue;

        struct timeval tv {};
        tv.tv_sec = timeout_sec_;
        tv.tv_usec = 0;
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

        if (connect(sock, p->ai_addr, p->ai_addrlen) == 0) {
            break;
        }
        close(sock);
        sock = -1;
    }
    freeaddrinfo(res);

    if (sock < 0) {
        throw std::runtime_error(
            "Failed to connect to ComfyUI at " + url_.host + ":" + std::to_string(url_.port)
        );
    }

    std::string full_path = url_.base_path;
    if (path_and_query.empty() || path_and_query.front() != '/') {
        full_path.push_back('/');
    }
    full_path += path_and_query;

    std::ostringstream req;
    req << method << " " << full_path << " HTTP/1.1\r\n";
    req << "Host: " << url_.host << ":" << url_.port << "\r\n";
    req << "User-Agent: Comfy3DAutoHarness/0.1.0\r\n";
    req << "Connection: close\r\n";
    for (const auto& [k, v] : headers) {
        req << k << ": " << v << "\r\n";
    }
    if (!body.empty() || method == "POST") {
        req << "Content-Length: " << body.size() << "\r\n";
    }
    req << "\r\n";

    std::string header_str = req.str();
    try {
        write_all(sock, header_str.data(), header_str.size());
        if (!body.empty()) {
            write_all(sock, body.data(), body.size());
        }
    } catch (...) {
        close(sock);
        throw;
    }

    std::string raw;
    char buf[16384];
    while (true) {
        ssize_t n = recv(sock, buf, sizeof(buf), 0);
        if (n > 0) {
            raw.append(buf, static_cast<size_t>(n));
        } else if (n == 0) {
            break;
        } else {
            if (errno == EINTR) continue;
            close(sock);
            throw std::runtime_error(std::string("Socket recv failed: ") + std::strerror(errno));
        }
    }
    close(sock);

    size_t hdr_end = raw.find("\r\n\r\n");
    if (hdr_end == std::string::npos) {
        throw std::runtime_error("Malformed HTTP response (missing header terminator)");
    }

    std::string hdr_block = raw.substr(0, hdr_end);
    std::string raw_body = raw.substr(hdr_end + 4);

    HttpResponse resp;
    std::istringstream hss(hdr_block);
    std::string status_line;
    std::getline(hss, status_line);
    {
        std::istringstream sl(status_line);
        std::string http_ver;
        sl >> http_ver >> resp.status_code;
    }

    std::string hline;
    while (std::getline(hss, hline)) {
        size_t colon = hline.find(':');
        if (colon == std::string::npos) continue;
        std::string key = to_lower(trim_ws(hline.substr(0, colon)));
        std::string val = trim_ws(hline.substr(colon + 1));
        resp.headers[key] = val;
    }

    auto te = resp.headers.find("transfer-encoding");
    if (te != resp.headers.end() && to_lower(te->second).find("chunked") != std::string::npos) {
        resp.body = decode_chunked(raw_body);
    } else {
        resp.body = std::move(raw_body);
    }

    return resp;
}

} // namespace comfy3d
