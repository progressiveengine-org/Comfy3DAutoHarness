// SPDX-License-Identifier: AGPL-3.0-only
#include "config.hpp"
#include "daemon.hpp"
#include "slicer.hpp"
#include "state.hpp"
#include "workflow.hpp"

#include <atomic>
#include <csignal>
#include <iostream>
#include <string>

namespace {

std::atomic<bool> g_stop_requested{false};

void handle_signal(int) {
    g_stop_requested.store(true);
}

void print_usage() {
    std::cout
        << "Comfy3DAutoHarness 0.1.0 (AGPL-3.0-only)\n"
        << "GitHub-watching C++20 daemon for automated local ComfyUI 3D mesh generation.\n\n"
        << "Usage:\n"
        << "  comfy3d-harness watch --config <config.toml>\n"
        << "  comfy3d-harness run-once --config <config.toml>\n"
        << "  comfy3d-harness status --config <config.toml>\n"
        << "  comfy3d-harness slice <turnaround_image> <output_dir> [--tile-size 768]\n"
        << "  comfy3d-harness validate-workflow <workflow_api.json>\n"
        << "  comfy3d-harness --version | --help\n";
}

std::string find_flag_value(int argc, char** argv, const std::string& flag, const std::string& def = "") {
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::string(argv[i]) == flag) {
            return std::string(argv[i + 1]);
        }
    }
    return def;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        print_usage();
        return 1;
    }

    const std::string cmd = argv[1];
    if (cmd == "--help" || cmd == "-h") {
        print_usage();
        return 0;
    }
    if (cmd == "--version" || cmd == "-v") {
        std::cout << "Comfy3DAutoHarness 0.1.0\n";
        return 0;
    }

    try {
        if (cmd == "validate-workflow") {
            if (argc < 3) {
                std::cerr << "Missing workflow JSON path.\n";
                return 2;
            }
            auto wf = comfy3d::load_workflow_template(argv[2]);
            auto ph = comfy3d::find_placeholders(wf);
            std::cout << "Valid JSON workflow: " << argv[2] << "\n";
            std::cout << "Placeholders found (" << ph.size() << "):";
            for (const auto& p : ph) std::cout << " {{" << p << "}}";
            std::cout << "\n";
            return 0;
        }

        if (cmd == "slice") {
            if (argc < 4) {
                std::cerr << "Usage: comfy3d-harness slice <turnaround_image> <output_dir> [--tile-size 768]\n";
                return 2;
            }
            comfy3d::SlicerConfig sc;
            std::string sz = find_flag_value(argc, argv, "--tile-size");
            if (!sz.empty()) sc.tile_size_px = std::stoi(sz);
            auto res = comfy3d::slice_turnaround_sheet(argv[2], argv[3], sc);
            std::cout << "Sliced 4 views (" << (res.used_auto_segments ? "auto-segmented" : "equal-4") << "):\n"
                      << "  front: " << res.front.string() << "\n"
                      << "  side:  " << res.side.string() << "\n"
                      << "  back:  " << res.back.string() << "\n"
                      << "  iso:   " << res.iso.string() << "\n";
            return 0;
        }

        if (cmd == "run-once" || cmd == "watch" || cmd == "status") {
            std::string cfg_path = find_flag_value(argc, argv, "--config", "config.toml");
            auto cfg = comfy3d::HarnessConfig::load_toml(cfg_path);

            if (cmd == "status") {
                std::filesystem::path manifest_abs = cfg.git.local_clone_dir / cfg.paths.manifest_path;
                auto manifest = comfy3d::StateManifest::load(manifest_abs);
                std::cout << "Manifest: " << manifest_abs.string()
                          << " (" << manifest.assets().size() << " assets)\n";
                for (const auto& [id, st] : manifest.assets()) {
                    std::cout << "  - " << id << " [" << st.status << ", " << st.workflow_mode
                              << ", attempts=" << st.attempts << "] -> " << st.output_relpath << "\n";
                }
                return 0;
            }

            comfy3d::HarnessDaemon daemon(cfg);
            if (cmd == "run-once") {
                auto rep = daemon.run_once();
                std::cout << "Run-once complete: discovered=" << rep.discovered
                          << " skipped=" << rep.skipped
                          << " succeeded=" << rep.succeeded
                          << " failed=" << rep.failed << "\n";
                return rep.failed > 0 ? 1 : 0;
            }

            std::signal(SIGINT, handle_signal);
            std::signal(SIGTERM, handle_signal);
            daemon.watch(g_stop_requested);
            return 0;
        }

        std::cerr << "Unknown command: " << cmd << "\n";
        print_usage();
        return 2;
    } catch (const std::exception& ex) {
        std::cerr << "Fatal error: " << ex.what() << "\n";
        return 1;
    }
}
