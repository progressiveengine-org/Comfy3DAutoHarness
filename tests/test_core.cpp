// SPDX-License-Identifier: AGPL-3.0-only
#include "config.hpp"
#include "http_client.hpp"
#include "json.hpp"
#include "sha256.hpp"
#include "workflow.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>

#define CHECK(cond)                                                                      \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            std::cerr << "CHECK FAILED at " << __FILE__ << ":" << __LINE__ << ": "       \
                      << #cond << "\n";                                                  \
            std::exit(1);                                                                \
        }                                                                                \
    } while (0)

int main() {
    using namespace comfy3d;

    // 1. Official NIST SHA-256 test vectors.
    CHECK(Sha256::hash_string("") ==
          "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(Sha256::hash_string("abc") ==
          "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(Sha256::hash_string("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");

    // 2. JSON round-trip & escaping.
    const std::string sample = R"({"a":123,"b":-4.5,"c":[true,false,null,"hi\n\"world\""],"d":{}})";
    JsonValue parsed = JsonValue::parse(sample);
    CHECK(parsed.at("a").as_int() == 123);
    CHECK(parsed.at("c").as_array()[0].as_bool() == true);
    CHECK(parsed.at("c").as_array()[2].is_null());
    CHECK(parsed.at("c").as_array()[3].as_string() == "hi\n\"world\"");
    JsonValue reparsed = JsonValue::parse(parsed.dump(2));
    CHECK(reparsed.at("c").as_array()[3].as_string() == "hi\n\"world\"");

    // 3. URL parsing & encoding.
    ParsedUrl u = HttpClient::parse_http_url("http://127.0.0.1:8188/sub/");
    CHECK(u.host == "127.0.0.1");
    CHECK(u.port == 8188);
    CHECK(u.base_path == "/sub");
    CHECK(HttpClient::url_encode("a b/c.glb") == "a%20b%2Fc.glb");

    // 4. Workflow placeholder discovery and typed substitution.
    JsonValue tmpl = JsonValue::parse(R"({
        "1": {"inputs": {"image": "{{IMAGE_FRONT}}", "seed": "{{SEED}}"}},
        "2": {"inputs": {"prefix": "mesh_{{OUTPUT_PREFIX}}"}}
    })");
    auto ph = find_placeholders(tmpl);
    CHECK(ph.count("IMAGE_FRONT") == 1);
    CHECK(ph.count("SEED") == 1);
    CHECK(ph.count("OUTPUT_PREFIX") == 1);

    JsonValue rendered = render_workflow(
        tmpl,
        {{"IMAGE_FRONT", "prop_front.png"}, {"OUTPUT_PREFIX", "med_cart"}},
        {{"SEED", 777}}
    );
    CHECK(rendered.at("1").at("inputs").at("image").as_string() == "prop_front.png");
    CHECK(rendered.at("1").at("inputs").at("seed").is_int());
    CHECK(rendered.at("1").at("inputs").at("seed").as_int() == 777);
    CHECK(rendered.at("2").at("inputs").at("prefix").as_string() == "mesh_med_cart");

    // 5. TOML config loader.
    auto tmp_cfg = std::filesystem::temp_directory_path() / "comfy3d_test_config.toml";
    {
        std::ofstream out(tmp_cfg);
        out << "[git]\nrepo_url = \"/tmp/r.git\"\nbranch = \"dev\"\nauto_push = false\n"
            << "[comfyui]\nbase_url = \"http://127.0.0.1:9999\"\ndefault_seed = 99\n"
            << "[slicer]\nbackdrop_rgb = [160, 161, 162]\ntile_size_px = 512\n";
    }
    HarnessConfig cfg = HarnessConfig::load_toml(tmp_cfg);
    CHECK(cfg.git.branch == "dev");
    CHECK(cfg.git.auto_push == false);
    CHECK(cfg.comfyui.default_seed == 99);
    CHECK(cfg.slicer.tile_size_px == 512);
    CHECK(cfg.slicer.backdrop_rgb[1] == 161);
    std::filesystem::remove(tmp_cfg);

    std::cout << "test_core PASSED\n";
    return 0;
}
