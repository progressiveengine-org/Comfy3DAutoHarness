// SPDX-License-Identifier: AGPL-3.0-only
#include "daemon.hpp"
#include "json.hpp"
#include "process.hpp"
#include "slicer.hpp"

#include <arpa/inet.h>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <netinet/in.h>
#include <sstream>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

#define CHECK(cond)                                                                      \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            std::cerr << "CHECK FAILED at " << __FILE__ << ":" << __LINE__ << ": "       \
                      << #cond << "\n";                                                  \
            std::exit(1);                                                                \
        }                                                                                \
    } while (0)

namespace {

// Minimal local POSIX mock ComfyUI HTTP server for real end-to-end testing.
class MockComfyServer {
public:
    MockComfyServer() {
        listen_fd_ = socket(AF_INET, SOCK_STREAM, 0);
        CHECK(listen_fd_ >= 0);
        int opt = 1;
        setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0; // ephemeral port
        int brc = bind(listen_fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
        CHECK(brc == 0);
        int lrc = listen(listen_fd_, 16);
        CHECK(lrc == 0);

        socklen_t len = sizeof(addr);
        int grc = getsockname(listen_fd_, reinterpret_cast<sockaddr*>(&addr), &len);
        CHECK(grc == 0);
        port_ = ntohs(addr.sin_port);
        CHECK(port_ > 0);

        thread_ = std::thread([this]() { serve_loop(); });
    }

    ~MockComfyServer() {
        stop_.store(true);
        shutdown(listen_fd_, SHUT_RDWR);
        close(listen_fd_);
        if (thread_.joinable()) thread_.join();
    }

    int port() const { return port_; }
    int upload_count() const { return uploads_.load(); }
    int prompt_count() const { return prompts_.load(); }

private:
    void serve_loop() {
        while (!stop_.load()) {
            int cfd = accept(listen_fd_, nullptr, nullptr);
            if (cfd < 0) break;
            handle_client(cfd);
            close(cfd);
        }
    }

    void handle_client(int cfd) {
        std::string req;
        char buf[8192];
        size_t hdr_end = std::string::npos;
        size_t content_len = 0;

        while (true) {
            ssize_t n = recv(cfd, buf, sizeof(buf), 0);
            if (n <= 0) break;
            req.append(buf, static_cast<size_t>(n));
            if (hdr_end == std::string::npos) {
                hdr_end = req.find("\r\n\r\n");
                if (hdr_end != std::string::npos) {
                    std::string hdrs = req.substr(0, hdr_end);
                    auto pos = hdrs.find("Content-Length:");
                    if (pos == std::string::npos) pos = hdrs.find("content-length:");
                    if (pos != std::string::npos) {
                        content_len = std::stoull(hdrs.substr(pos + 15));
                    }
                }
            }
            if (hdr_end != std::string::npos && req.size() >= hdr_end + 4 + content_len) {
                break;
            }
        }

        std::istringstream ss(req);
        std::string method, target;
        ss >> method >> target;

        std::string resp_body;
        std::string content_type = "application/json";

        if (target == "/system_stats") {
            resp_body = R"({"system":{"os":"linux","comfyui_version":"mock"}})";
        } else if (target == "/upload/image") {
            int idx = ++uploads_;
            resp_body = R"({"name":"uploaded_)" + std::to_string(idx) + R"(.png","subfolder":"","type":"input"})";
        } else if (target == "/prompt") {
            int idx = ++prompts_;
            resp_body = R"({"prompt_id":"job_)" + std::to_string(idx) + R"(","number":1})";
        } else if (target.rfind("/history/", 0) == 0) {
            std::string pid = target.substr(9);
            resp_body = R"({")" + pid + R"(":{"status":{"completed":true,"status_str":"success"},)"
                        R"("outputs":{"7":{"meshes":[{"filename":")" + pid +
                        R"(_mesh.glb","subfolder":"","type":"output"}]}}}})";
        } else if (target.rfind("/view?", 0) == 0) {
            content_type = "model/gltf-binary";
            // Minimal valid GLB header magic + payload bytes.
            resp_body = std::string("glTF\x02\x00\x00\x00\x14\x00\x00\x00MOCKGLB!", 20);
        } else {
            resp_body = R"({"error":"not_found"})";
        }

        std::ostringstream out;
        out << "HTTP/1.1 200 OK\r\n"
            << "Content-Type: " << content_type << "\r\n"
            << "Content-Length: " << resp_body.size() << "\r\n"
            << "Connection: close\r\n\r\n"
            << resp_body;
        std::string wire = out.str();
        send(cfd, wire.data(), wire.size(), 0);
    }

    int listen_fd_ = -1;
    int port_ = 0;
    std::atomic<bool> stop_{false};
    std::atomic<int> uploads_{0};
    std::atomic<int> prompts_{0};
    std::thread thread_;
};

void git_ok(const std::vector<std::string>& args, const std::filesystem::path& cwd = {}) {
    std::vector<std::string> cmd = {"git"};
    cmd.insert(cmd.end(), args.begin(), args.end());
    auto r = comfy3d::run_process(cmd, cwd, {
        {"GIT_AUTHOR_NAME", "Tester"},
        {"GIT_AUTHOR_EMAIL", "tester@example.com"},
        {"GIT_COMMITTER_NAME", "Tester"},
        {"GIT_COMMITTER_EMAIL", "tester@example.com"},
    });
    if (r.exit_code != 0) {
        std::cerr << "git failed: " << r.stderr_text << "\n";
        CHECK(false);
    }
}

} // namespace

int main() {
    using namespace comfy3d;

    const auto root = std::filesystem::temp_directory_path() / "comfy3d_e2e_harness";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);

    // 1. Create a local bare "GitHub remote" repository and push an initial turnaround reference sheet.
    const auto bare_repo = root / "remote.git";
    const auto seed_clone = root / "seed_clone";
    git_ok({"init", "--bare", "--initial-branch=main", bare_repo.string()});
    git_ok({"clone", bare_repo.string(), seed_clone.string()});

    auto inbox = seed_clone / "assets" / "3d_inbox";
    std::filesystem::create_directories(inbox);

    // Create a real PNG turnaround sheet in inbox.
    RgbImage sheet;
    sheet.width = 400;
    sheet.height = 100;
    sheet.rgb.assign(400 * 100 * 3, 162);
    for (int i = 0; i < 4; ++i) {
        for (int y = 20; y < 80; ++y) {
            for (int x = i * 100 + 20; x < i * 100 + 80; ++x) {
                uint8_t* p = sheet.rgb.data() + (static_cast<size_t>(y) * 400 + x) * 3;
                p[0] = 30; p[1] = 180; p[2] = 90;
            }
        }
    }
    save_png_rgb(inbox / "med_defib_turnaround.png", sheet);

    git_ok({"add", "."}, seed_clone);
    git_ok({"commit", "-m", "Add med_defib turnaround reference"}, seed_clone);
    git_ok({"push", "origin", "main"}, seed_clone);

    // 2. Write minimal mock workflow templates.
    auto wf_dir = root / "workflows";
    std::filesystem::create_directories(wf_dir);
    {
        std::ofstream f(wf_dir / "single.json");
        f << R"({"1":{"inputs":{"image":"{{IMAGE_PRIMARY}}","prefix":"{{OUTPUT_PREFIX}}","seed":"{{SEED}}"}}})";
    }
    {
        std::ofstream f(wf_dir / "multi.json");
        f << R"({"1":{"inputs":{"f":"{{IMAGE_FRONT}}","s":"{{IMAGE_SIDE}}","b":"{{IMAGE_BACK}}","i":"{{IMAGE_ISO}}","seed":"{{SEED}}"}}})";
    }

    // 3. Spin up the mock ComfyUI HTTP server and run HarnessDaemon::run_once().
    MockComfyServer server;

    HarnessConfig cfg;
    cfg.git.repo_url = bare_repo.string();
    cfg.git.local_clone_dir = root / "harness_clone";
    cfg.git.branch = "main";
    cfg.git.auto_push = true;
    cfg.paths.inbox_dir = "assets/3d_inbox";
    cfg.paths.output_dir = "assets/models/generated";
    cfg.paths.manifest_path = "assets/models/generated/comfy3d_manifest.json";
    cfg.paths.temp_dir = root / "tmp";
    cfg.comfyui.base_url = "http://127.0.0.1:" + std::to_string(server.port());
    cfg.comfyui.workflow_single_view = wf_dir / "single.json";
    cfg.comfyui.workflow_multi_view = wf_dir / "multi.json";
    cfg.comfyui.poll_history_sec = 0.05;
    cfg.slicer.tile_size_px = 128;
    cfg.blender.enabled = false;

    HarnessDaemon daemon(cfg);

    // First pass: discovers turnaround sheet, auto-slices into 4 views, uploads 4 images, runs 1 prompt, pushes GLB!
    CycleReport r1 = daemon.run_once();
    CHECK(r1.discovered == 1);
    CHECK(r1.succeeded == 1);
    CHECK(r1.failed == 0);
    CHECK(server.upload_count() == 4);
    CHECK(server.prompt_count() == 1);

    // Second pass: must be idempotent (0 uploads, 0 prompts, 1 skipped).
    CycleReport r2 = daemon.run_once();
    CHECK(r2.discovered == 1);
    CHECK(r2.skipped == 1);
    CHECK(r2.succeeded == 0);
    CHECK(server.prompt_count() == 1);

    // Verify the remote repo actually received the generated GLB and manifest!
    git_ok({"pull", "origin", "main"}, seed_clone);
    auto out_glb = seed_clone / "assets" / "models" / "generated" / "med_defib.glb";
    auto out_manifest = seed_clone / "assets" / "models" / "generated" / "comfy3d_manifest.json";
    CHECK(std::filesystem::exists(out_glb));
    CHECK(std::filesystem::exists(out_manifest));

    std::ifstream glb_in(out_glb, std::ios::binary);
    char magic[4] = {};
    glb_in.read(magic, 4);
    CHECK(std::memcmp(magic, "glTF", 4) == 0);

    std::filesystem::remove_all(root);
    std::cout << "test_e2e_harness PASSED\n";
    return 0;
}
