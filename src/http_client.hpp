// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace comfy3d {

struct ParsedUrl {
    std::string host;
    int port = 80;
    std::string base_path;
};

struct HttpResponse {
    int status_code = 0;
    std::map<std::string, std::string> headers;
    std::string body;
};

class HttpClient {
public:
    HttpClient(std::string base_url, int timeout_sec = 30);

    HttpResponse get(const std::string& path_and_query) const;
    HttpResponse post_json(const std::string& path, const std::string& json_body) const;
    HttpResponse post_multipart_file(
        const std::string& path,
        const std::string& field_name,
        const std::string& filename,
        const std::string& content_type,
        const std::string& file_bytes,
        const std::vector<std::pair<std::string, std::string>>& extra_fields = {}
    ) const;

    static ParsedUrl parse_http_url(std::string_view url);
    static std::string url_encode(std::string_view value);

private:
    HttpResponse send_request(
        const std::string& method,
        const std::string& path_and_query,
        const std::vector<std::pair<std::string, std::string>>& headers,
        const std::string& body
    ) const;

    ParsedUrl url_;
    int timeout_sec_ = 30;
};

} // namespace comfy3d
