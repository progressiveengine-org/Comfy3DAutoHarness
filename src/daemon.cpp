// SPDX-License-Identifier: AGPL-3.0-only
#include "daemon.hpp"
#include "comfy_client.hpp"
#include "git_sync.hpp"
#include "postprocess.hpp"
#include "sha256.hpp"
#include "slicer.hpp"
#include "state.hpp"
#include "workflow.hpp"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <map>
#include <stdexcept>
#include <thread>

namespace comfy3d {
namespace {

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

bool is_image_file(const std::filesystem::path& p) {
    std::string ext = to_lower(p.extension().string());
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".webp";
}

bool ends_with(const std::string& s, const std::string& suffix) {
    return !suffix.empty() && s.size() >= suffix.size() &&
           s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::string compute_job_fingerprint(
    const std::vector<std::filesystem::path>& files,
    const std::filesystem::path& meta_file
) {
    std::vector<std::filesystem::path> sorted = files;
    if (!meta_file.empty() && std::filesystem::exists(meta_file)) {
        sorted.push_back(meta_file);
    }
    std::sort(sorted.begin(), sorted.end());

    Sha256 acc;
    for (const auto& f : sorted) {
        acc.update(f.filename().string());
        acc.update(":");
        acc.update(Sha256::hash_file(f));
        acc.update("\n");
    }
    return acc.digest_hex();
}

std::filesystem::path pick_view_file(
    const std::vector<std::filesystem::path>& files,
    const std::vector<std::string>& keywords,
    size_t fallback_index
) {
    for (const auto& f : files) {
        std::string stem = to_lower(f.stem().string());
        for (const auto& kw : keywords) {
            if (stem.find(kw) != std::string::npos) return f;
        }
    }
    return files[std::min(fallback_index, files.size() - 1)];
}

} // namespace

HarnessDaemon::HarnessDaemon(HarnessConfig cfg) : cfg_(std::move(cfg)) {}

std::vector<InboxJob> HarnessDaemon::scan_inbox(const std::filesystem::path& repo_root) const {
    std::filesystem::path inbox = repo_root / cfg_.paths.inbox_dir;
    std::vector<InboxJob> jobs;
    if (!std::filesystem::exists(inbox)) {
        return jobs;
    }

    std::vector<std::filesystem::directory_entry> entries;
    for (const auto& e : std::filesystem::directory_iterator(inbox)) {
        entries.push_back(e);
    }
    std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
        return a.path().filename().string() < b.path().filename().string();
    });

    for (const auto& entry : entries) {
        std::string name = entry.path().filename().string();
        if (!name.empty() && name.front() == '.') continue;

        if (entry.is_directory()) {
            InboxJob job;
            job.asset_id = name;
            job.is_directory = true;
            for (const auto& child : std::filesystem::directory_iterator(entry.path())) {
                if (!child.is_regular_file()) continue;
                std::string cname = child.path().filename().string();
                if (cname == "meta.json") {
                    job.meta_file = child.path();
                } else if (is_image_file(child.path())) {
                    job.source_files.push_back(child.path());
                }
            }
            if (job.source_files.empty()) continue;
            std::sort(job.source_files.begin(), job.source_files.end());
            job.input_sha256 = compute_job_fingerprint(job.source_files, job.meta_file);
            jobs.push_back(std::move(job));
        } else if (entry.is_regular_file() && is_image_file(entry.path())) {
            InboxJob job;
            std::string stem = entry.path().stem().string();
            if (cfg_.slicer.enable_auto_slice && ends_with(stem, cfg_.slicer.turnaround_suffix)) {
                job.is_turnaround_sheet = true;
                job.asset_id = stem.substr(0, stem.size() - cfg_.slicer.turnaround_suffix.size());
            } else {
                job.asset_id = stem;
            }
            if (job.asset_id.empty()) job.asset_id = stem;
            job.source_files.push_back(entry.path());

            std::filesystem::path sidecar_meta = entry.path().parent_path() / (job.asset_id + ".meta.json");
            if (std::filesystem::exists(sidecar_meta)) {
                job.meta_file = sidecar_meta;
            }
            job.input_sha256 = compute_job_fingerprint(job.source_files, job.meta_file);
            jobs.push_back(std::move(job));
        }
    }

    return jobs;
}

CycleReport HarnessDaemon::run_once() const {
    CycleReport rep;
    GitSync git(cfg_.git);
    git.ensure_cloned_and_synced();

    const std::filesystem::path repo_root = git.repo_dir();
    const std::filesystem::path manifest_abs = repo_root / cfg_.paths.manifest_path;
    StateManifest manifest = StateManifest::load(manifest_abs);

    std::vector<InboxJob> jobs = scan_inbox(repo_root);
    rep.discovered = static_cast<int>(jobs.size());

    if (jobs.empty()) {
        std::cout << "[harness] Inbox '" << cfg_.paths.inbox_dir << "' has 0 assets.\n";
        return rep;
    }

    ComfyClient comfy(cfg_.comfyui);
    std::vector<InboxJob> pending;
    for (const auto& job : jobs) {
        if (manifest.is_up_to_date(job.asset_id, job.input_sha256, repo_root)) {
            ++rep.skipped;
            continue;
        }
        if (manifest.is_permanently_failed(job.asset_id, job.input_sha256, cfg_.daemon.max_retries)) {
            ++rep.skipped;
            continue;
        }
        pending.push_back(job);
    }

    if (pending.empty()) {
        std::cout << "[harness] All " << rep.discovered << " assets are up to date.\n";
        return rep;
    }

    if (!comfy.is_healthy()) {
        throw std::runtime_error(
            "ComfyUI server is unreachable at " + cfg_.comfyui.base_url +
            " while " + std::to_string(pending.size()) + " job(s) are pending."
        );
    }

    for (const auto& job : pending) {
        std::cout << "[harness] Processing asset '" << job.asset_id
                  << "' (sha256=" << job.input_sha256.substr(0, 12) << ")...\n";

        AssetState& st = manifest[job.asset_id];
        if (st.input_sha256 != job.input_sha256) {
            st = AssetState{};
            st.input_sha256 = job.input_sha256;
        }
        st.attempts += 1;

        try {
            AssetMetaOverrides meta = load_asset_meta(job.meta_file);
            int64_t seed = meta.seed >= 0 ? meta.seed : cfg_.comfyui.default_seed;
            std::filesystem::path work_dir = cfg_.paths.temp_dir / job.asset_id;
            std::filesystem::create_directories(work_dir);

            std::map<std::string, std::string> str_vars;
            str_vars["OUTPUT_PREFIX"] = job.asset_id;
            std::map<std::string, int64_t> int_vars = {{"SEED", seed}};

            bool use_multi = false;
            if (meta.preferred_mode == "multi_view") {
                use_multi = true;
            } else if (meta.preferred_mode == "single_view") {
                use_multi = false;
            } else if (job.is_turnaround_sheet || job.source_files.size() >= 2) {
                use_multi = true;
            }

            if (job.is_turnaround_sheet) {
                SlicedTurnaround tiles = slice_turnaround_sheet(
                    job.source_files.front(), work_dir / "slices", cfg_.slicer
                );
                std::string u_front = comfy.upload_image(tiles.front, job.asset_id + "_front.png");
                std::string u_side  = comfy.upload_image(tiles.side,  job.asset_id + "_side.png");
                std::string u_back  = comfy.upload_image(tiles.back,  job.asset_id + "_back.png");
                std::string u_iso   = comfy.upload_image(tiles.iso,   job.asset_id + "_iso.png");
                str_vars["IMAGE_FRONT"]   = u_front;
                str_vars["IMAGE_SIDE"]    = u_side;
                str_vars["IMAGE_BACK"]    = u_back;
                str_vars["IMAGE_ISO"]     = u_iso;
                str_vars["IMAGE_PRIMARY"] = u_iso;
            } else if (use_multi) {
                auto f_front = pick_view_file(job.source_files, {"front", "01"}, 0);
                auto f_side  = pick_view_file(job.source_files, {"side", "left", "right", "02"}, 1);
                auto f_back  = pick_view_file(job.source_files, {"back", "rear", "03"}, 2);
                auto f_iso   = pick_view_file(job.source_files, {"iso", "34", "persp", "04"}, 3);
                std::string u_front = comfy.upload_image(f_front, job.asset_id + "_front" + f_front.extension().string());
                std::string u_side  = comfy.upload_image(f_side,  job.asset_id + "_side" + f_side.extension().string());
                std::string u_back  = comfy.upload_image(f_back,  job.asset_id + "_back" + f_back.extension().string());
                std::string u_iso   = comfy.upload_image(f_iso,   job.asset_id + "_iso" + f_iso.extension().string());
                str_vars["IMAGE_FRONT"]   = u_front;
                str_vars["IMAGE_SIDE"]    = u_side;
                str_vars["IMAGE_BACK"]    = u_back;
                str_vars["IMAGE_ISO"]     = u_iso;
                str_vars["IMAGE_PRIMARY"] = u_front;
            } else {
                const auto& primary = job.source_files.front();
                std::string u_primary = comfy.upload_image(
                    primary, job.asset_id + primary.extension().string()
                );
                str_vars["IMAGE_PRIMARY"] = u_primary;
                str_vars["IMAGE_FRONT"]   = u_primary;
                str_vars["IMAGE_SIDE"]    = u_primary;
                str_vars["IMAGE_BACK"]    = u_primary;
                str_vars["IMAGE_ISO"]     = u_primary;
            }

            std::filesystem::path wf_path = use_multi
                                                ? cfg_.comfyui.workflow_multi_view
                                                : cfg_.comfyui.workflow_single_view;
            JsonValue tmpl = load_workflow_template(wf_path);
            JsonValue rendered = render_workflow(tmpl, str_vars, int_vars);

            std::string prompt_id = comfy.queue_prompt(rendered);
            std::cout << "[harness] Queued ComfyUI prompt_id=" << prompt_id
                      << " (" << (use_multi ? "multi_view" : "single_view") << ")\n";

            std::vector<ComfyArtifact> artifacts = comfy.wait_for_mesh_outputs(prompt_id);
            const ComfyArtifact& chosen = artifacts.front();

            std::string out_ext = std::filesystem::path(chosen.filename).extension().string();
            if (out_ext.empty()) out_ext = ".glb";
            std::filesystem::path raw_download = work_dir / (job.asset_id + "_raw" + out_ext);
            comfy.download_artifact(chosen, raw_download);

            std::filesystem::path out_rel = std::filesystem::path(cfg_.paths.output_dir) / (job.asset_id + ".glb");
            std::filesystem::path out_abs = repo_root / out_rel;
            std::filesystem::create_directories(out_abs.parent_path());

            std::filesystem::path preview_rel;
            std::vector<std::filesystem::path> files_to_commit;

            if (cfg_.blender.enabled) {
                std::filesystem::path preview_abs;
                if (cfg_.blender.render_preview_png) {
                    preview_rel = std::filesystem::path(cfg_.paths.output_dir) / (job.asset_id + "_preview.png");
                    preview_abs = repo_root / preview_rel;
                }
                run_blender_finalize(cfg_.blender, raw_download, out_abs, preview_abs, meta);
                if (!preview_rel.empty() && std::filesystem::exists(preview_abs)) {
                    files_to_commit.push_back(preview_rel);
                }
            } else {
                // Keep exact extension if raw file is non-GLB without Blender conversion.
                out_rel = std::filesystem::path(cfg_.paths.output_dir) / (job.asset_id + out_ext);
                out_abs = repo_root / out_rel;
                std::filesystem::copy_file(
                    raw_download, out_abs, std::filesystem::copy_options::overwrite_existing
                );
            }

            files_to_commit.push_back(out_rel);

            st.status = "completed";
            st.output_relpath = out_rel.generic_string();
            st.preview_relpath = preview_rel.generic_string();
            st.workflow_mode = use_multi ? "multi_view" : "single_view";
            st.updated_utc = StateManifest::now_utc_iso8601();
            st.last_error.clear();

            manifest.save(manifest_abs);
            files_to_commit.push_back(std::filesystem::path(cfg_.paths.manifest_path));

            git.commit_and_push(
                files_to_commit,
                "assets(3d): generate " + job.asset_id + " via Comfy3DAutoHarness"
            );

            std::cout << "[harness] Completed '" << job.asset_id << "' -> " << st.output_relpath << "\n";
            ++rep.succeeded;
        } catch (const std::exception& ex) {
            st.status = "failed";
            st.updated_utc = StateManifest::now_utc_iso8601();
            st.last_error = ex.what();
            manifest.save(manifest_abs);
            std::cerr << "[harness] ERROR on asset '" << job.asset_id << "': " << ex.what() << "\n";
            ++rep.failed;
        }
    }

    return rep;
}

void HarnessDaemon::watch(std::atomic<bool>& stop_flag) const {
    std::cout << "[harness] Starting watch loop (poll_interval="
              << cfg_.daemon.poll_interval_sec << "s)...\n";
    while (!stop_flag.load()) {
        try {
            CycleReport rep = run_once();
            if (rep.succeeded > 0 || rep.failed > 0) {
                std::cout << "[harness] Cycle summary: discovered=" << rep.discovered
                          << " skipped=" << rep.skipped
                          << " succeeded=" << rep.succeeded
                          << " failed=" << rep.failed << "\n";
            }
        } catch (const std::exception& ex) {
            std::cerr << "[harness] Poll cycle error: " << ex.what() << "\n";
        }

        for (int s = 0; s < cfg_.daemon.poll_interval_sec && !stop_flag.load(); ++s) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
    }
    std::cout << "[harness] Shutdown requested; exiting cleanly.\n";
}

} // namespace comfy3d
