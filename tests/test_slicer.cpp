// SPDX-License-Identifier: AGPL-3.0-only
#include "slicer.hpp"

#include <cstdlib>
#include <filesystem>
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

    const auto root = std::filesystem::temp_directory_path() / "comfy3d_test_slicer";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);

    // Build a synthetic 1344x756 studio turnaround sheet with 4 distinct objects on RGB(162,162,162).
    RgbImage sheet;
    sheet.width = 1344;
    sheet.height = 756;
    sheet.rgb.resize(static_cast<size_t>(sheet.width) * static_cast<size_t>(sheet.height) * 3);
    for (size_t i = 0; i < sheet.rgb.size(); i += 3) {
        sheet.rgb[i] = 162;
        sheet.rgb[i + 1] = 162;
        sheet.rgb[i + 2] = 162;
    }

    // 4 asymmetrically spaced silhouettes (like a wide side-view gurney in slot #2).
    const int boxes[4][4] = {
        {40,  220, 180, 620},
        {290, 680, 220, 620},
        {740, 920, 180, 620},
        {980, 1290, 200, 620},
    };
    const uint8_t colors[4][3] = {
        {200, 40, 40},
        {40, 180, 40},
        {40, 40, 200},
        {220, 180, 20},
    };
    for (int b = 0; b < 4; ++b) {
        for (int y = boxes[b][2]; y < boxes[b][3]; ++y) {
            for (int x = boxes[b][0]; x < boxes[b][1]; ++x) {
                uint8_t* p = sheet.rgb.data() + (static_cast<size_t>(y) * sheet.width + x) * 3;
                p[0] = colors[b][0];
                p[1] = colors[b][1];
                p[2] = colors[b][2];
            }
        }
    }

    auto sheet_path = root / "test_prop_turnaround.png";
    save_png_rgb(sheet_path, sheet);

    SlicerConfig cfg;
    cfg.tile_size_px = 512;
    SlicedTurnaround res = slice_turnaround_sheet(sheet_path, root / "out", cfg);

    CHECK(res.used_auto_segments);
    CHECK(std::filesystem::exists(res.front));
    CHECK(std::filesystem::exists(res.side));
    CHECK(std::filesystem::exists(res.back));
    CHECK(std::filesystem::exists(res.iso));

    RgbImage t_side = load_image_rgb(res.side);
    CHECK(t_side.width == 512 && t_side.height == 512);
    // Center pixel of tile #2 must be green (from slot #2).
    const uint8_t* cp = t_side.rgb.data() + (static_cast<size_t>(256) * 512 + 256) * 3;
    CHECK(cp[1] > 150 && cp[0] < 80);

    std::filesystem::remove_all(root);
    std::cout << "test_slicer PASSED\n";
    return 0;
}
