// SPDX-License-Identifier: AGPL-3.0-only
#include "slicer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <jpeglib.h>
#include <png.h>
#include <stdexcept>

namespace comfy3d {
namespace {

std::string lower_ext(const std::filesystem::path& p) {
    std::string e = p.extension().string();
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return e;
}

RgbImage load_png(const std::filesystem::path& path) {
    FILE* fp = std::fopen(path.c_str(), "rb");
    if (!fp) throw std::runtime_error("Cannot open PNG: " + path.string());

    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    png_infop info = png ? png_create_info_struct(png) : nullptr;
    if (!png || !info) {
        if (png) png_destroy_read_struct(&png, &info, nullptr);
        std::fclose(fp);
        throw std::runtime_error("libpng init failed");
    }

    if (setjmp(png_jmpbuf(png))) {
        png_destroy_read_struct(&png, &info, nullptr);
        std::fclose(fp);
        throw std::runtime_error("libpng decode failed: " + path.string());
    }

    png_init_io(png, fp);
    png_read_info(png, info);

    png_uint_32 w = png_get_image_width(png, info);
    png_uint_32 h = png_get_image_height(png, info);
    png_byte color_type = png_get_color_type(png, info);
    png_byte bit_depth = png_get_bit_depth(png, info);

    if (bit_depth == 16) png_set_strip_16(png);
    if (color_type == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png);
    if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8) png_set_expand_gray_1_2_4_to_8(png);
    if (png_get_valid(png, info, PNG_INFO_tRNS)) png_set_tRNS_to_alpha(png);
    if (color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_GRAY_ALPHA) {
        png_set_gray_to_rgb(png);
    }
    if (color_type & PNG_COLOR_MASK_ALPHA) {
        png_color_16 bg = {0, 162, 162, 162, 162};
        png_set_background(png, &bg, PNG_BACKGROUND_GAMMA_SCREEN, 0, 1.0);
    }

    png_read_update_info(png, info);

    RgbImage out;
    out.width = static_cast<int>(w);
    out.height = static_cast<int>(h);
    out.rgb.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 3);

    std::vector<png_bytep> rows(h);
    for (png_uint_32 y = 0; y < h; ++y) {
        rows[y] = out.rgb.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 3;
    }
    png_read_image(png, rows.data());
    png_destroy_read_struct(&png, &info, nullptr);
    std::fclose(fp);
    return out;
}

RgbImage load_jpeg(const std::filesystem::path& path) {
    FILE* fp = std::fopen(path.c_str(), "rb");
    if (!fp) throw std::runtime_error("Cannot open JPEG: " + path.string());

    struct jpeg_decompress_struct cinfo {};
    struct jpeg_error_mgr jerr {};
    cinfo.err = jpeg_std_error(&jerr);
    jpeg_create_decompress(&cinfo);
    jpeg_stdio_src(&cinfo, fp);
    jpeg_read_header(&cinfo, TRUE);
    cinfo.out_color_space = JCS_RGB;
    jpeg_start_decompress(&cinfo);

    RgbImage out;
    out.width = static_cast<int>(cinfo.output_width);
    out.height = static_cast<int>(cinfo.output_height);
    out.rgb.resize(static_cast<size_t>(out.width) * static_cast<size_t>(out.height) * 3);

    while (cinfo.output_scanline < cinfo.output_height) {
        uint8_t* row = out.rgb.data() + static_cast<size_t>(cinfo.output_scanline) * static_cast<size_t>(out.width) * 3;
        jpeg_read_scanlines(&cinfo, &row, 1);
    }

    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    std::fclose(fp);
    return out;
}

RgbImage crop_pad_resize_square(
    const RgbImage& src,
    int x0,
    int x1,
    int target_size,
    const std::array<int, 3>& bg
) {
    int cw = std::max(1, x1 - x0);
    int ch = src.height;
    int side = std::max(cw, ch);

    RgbImage padded;
    padded.width = side;
    padded.height = side;
    padded.rgb.resize(static_cast<size_t>(side) * static_cast<size_t>(side) * 3);
    for (size_t i = 0; i < padded.rgb.size(); i += 3) {
        padded.rgb[i]     = static_cast<uint8_t>(bg[0]);
        padded.rgb[i + 1] = static_cast<uint8_t>(bg[1]);
        padded.rgb[i + 2] = static_cast<uint8_t>(bg[2]);
    }

    int ox = (side - cw) / 2;
    int oy = (side - ch) / 2;
    for (int y = 0; y < ch; ++y) {
        const uint8_t* srow = src.rgb.data() + (static_cast<size_t>(y) * src.width + x0) * 3;
        uint8_t* drow = padded.rgb.data() + (static_cast<size_t>(y + oy) * side + ox) * 3;
        std::copy(srow, srow + static_cast<size_t>(cw) * 3, drow);
    }

    if (side == target_size) return padded;

    // Bilinear resize to exact target_size x target_size.
    RgbImage dst;
    dst.width = target_size;
    dst.height = target_size;
    dst.rgb.resize(static_cast<size_t>(target_size) * static_cast<size_t>(target_size) * 3);

    const float scale = static_cast<float>(side) / static_cast<float>(target_size);
    for (int y = 0; y < target_size; ++y) {
        float fy = (static_cast<float>(y) + 0.5f) * scale - 0.5f;
        int y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, side - 1);
        int y1 = std::clamp(y0 + 1, 0, side - 1);
        float wy = std::clamp(fy - static_cast<float>(y0), 0.0f, 1.0f);

        for (int x = 0; x < target_size; ++x) {
            float fx = (static_cast<float>(x) + 0.5f) * scale - 0.5f;
            int sx0 = std::clamp(static_cast<int>(std::floor(fx)), 0, side - 1);
            int sx1 = std::clamp(sx0 + 1, 0, side - 1);
            float wx = std::clamp(fx - static_cast<float>(sx0), 0.0f, 1.0f);

            const uint8_t* p00 = padded.rgb.data() + (static_cast<size_t>(y0) * side + sx0) * 3;
            const uint8_t* p10 = padded.rgb.data() + (static_cast<size_t>(y0) * side + sx1) * 3;
            const uint8_t* p01 = padded.rgb.data() + (static_cast<size_t>(y1) * side + sx0) * 3;
            const uint8_t* p11 = padded.rgb.data() + (static_cast<size_t>(y1) * side + sx1) * 3;
            uint8_t* dp = dst.rgb.data() + (static_cast<size_t>(y) * target_size + x) * 3;

            for (int c = 0; c < 3; ++c) {
                float top = p00[c] * (1.0f - wx) + p10[c] * wx;
                float bot = p01[c] * (1.0f - wx) + p11[c] * wx;
                dp[c] = static_cast<uint8_t>(std::clamp(std::lround(top * (1.0f - wy) + bot * wy), 0l, 255l));
            }
        }
    }
    return dst;
}

} // namespace

RgbImage load_image_rgb(const std::filesystem::path& path) {
    std::string ext = lower_ext(path);
    if (ext == ".png") return load_png(path);
    if (ext == ".jpg" || ext == ".jpeg") return load_jpeg(path);
    throw std::runtime_error("Unsupported image extension for slicer: " + ext);
}

void save_png_rgb(const std::filesystem::path& path, const RgbImage& img) {
    std::filesystem::create_directories(path.parent_path());
    FILE* fp = std::fopen(path.c_str(), "wb");
    if (!fp) throw std::runtime_error("Cannot open PNG for writing: " + path.string());

    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    png_infop info = png ? png_create_info_struct(png) : nullptr;
    if (!png || !info) {
        if (png) png_destroy_write_struct(&png, &info);
        std::fclose(fp);
        throw std::runtime_error("libpng write init failed");
    }

    if (setjmp(png_jmpbuf(png))) {
        png_destroy_write_struct(&png, &info);
        std::fclose(fp);
        throw std::runtime_error("libpng write failed: " + path.string());
    }

    png_init_io(png, fp);
    png_set_IHDR(
        png, info,
        static_cast<png_uint_32>(img.width),
        static_cast<png_uint_32>(img.height),
        8, PNG_COLOR_TYPE_RGB,
        PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT
    );
    png_write_info(png, info);

    std::vector<png_bytep> rows(static_cast<size_t>(img.height));
    for (int y = 0; y < img.height; ++y) {
        rows[static_cast<size_t>(y)] = const_cast<png_bytep>(
            img.rgb.data() + static_cast<size_t>(y) * static_cast<size_t>(img.width) * 3
        );
    }
    png_write_image(png, rows.data());
    png_write_end(png, nullptr);
    png_destroy_write_struct(&png, &info);
    std::fclose(fp);
}

SlicedTurnaround slice_turnaround_sheet(
    const std::filesystem::path& sheet_path,
    const std::filesystem::path& out_dir,
    const SlicerConfig& cfg
) {
    RgbImage img = load_image_rgb(sheet_path);
    std::filesystem::create_directories(out_dir);

    // Detect foreground columns where pixels differ from backdrop_rgb by > foreground_threshold.
    std::vector<bool> col_fg(static_cast<size_t>(img.width), false);
    for (int x = 0; x < img.width; ++x) {
        int count = 0;
        for (int y = 0; y < img.height; ++y) {
            const uint8_t* p = img.rgb.data() + (static_cast<size_t>(y) * img.width + x) * 3;
            int dr = std::abs(static_cast<int>(p[0]) - cfg.backdrop_rgb[0]);
            int dg = std::abs(static_cast<int>(p[1]) - cfg.backdrop_rgb[1]);
            int db = std::abs(static_cast<int>(p[2]) - cfg.backdrop_rgb[2]);
            if (std::max({dr, dg, db}) > cfg.foreground_threshold) {
                ++count;
                if (count > 10) {
                    col_fg[static_cast<size_t>(x)] = true;
                    break;
                }
            }
        }
    }

    std::vector<std::pair<int, int>> segs;
    bool in_seg = false;
    int start = 0;
    for (int x = 0; x < img.width; ++x) {
        if (col_fg[static_cast<size_t>(x)] && !in_seg) {
            start = x;
            in_seg = true;
        } else if (!col_fg[static_cast<size_t>(x)] && in_seg) {
            if (x - start > 20) segs.emplace_back(start, x);
            in_seg = false;
        }
    }
    if (in_seg && img.width - start > 20) segs.emplace_back(start, img.width);

    std::vector<std::pair<int, int>> merged;
    for (const auto& [s, e] : segs) {
        if (!merged.empty() && s - merged.back().second < 20) {
            merged.back().second = e;
        } else {
            merged.emplace_back(s, e);
        }
    }

    SlicedTurnaround res;
    std::array<std::pair<int, int>, 4> cuts{};
    if (merged.size() == 4) {
        res.used_auto_segments = true;
        for (int i = 0; i < 4; ++i) {
            int left = (i == 0) ? 0 : (merged[i - 1].second + merged[i].first) / 2;
            int right = (i == 3) ? img.width : (merged[i].second + merged[i + 1].first) / 2;
            cuts[static_cast<size_t>(i)] = {left, right};
        }
    } else {
        res.used_auto_segments = false;
        int cw = img.width / 4;
        for (int i = 0; i < 4; ++i) {
            cuts[static_cast<size_t>(i)] = {i * cw, (i == 3) ? img.width : (i + 1) * cw};
        }
    }

    const std::array<std::string, 4> names = {"01_front.png", "02_side.png", "03_back.png", "04_iso34.png"};
    std::array<std::filesystem::path*, 4> targets = {&res.front, &res.side, &res.back, &res.iso};

    for (size_t i = 0; i < 4; ++i) {
        RgbImage tile = crop_pad_resize_square(
            img, cuts[i].first, cuts[i].second, cfg.tile_size_px, cfg.backdrop_rgb
        );
        std::filesystem::path p = out_dir / names[i];
        save_png_rgb(p, tile);
        *targets[i] = p;
    }

    return res;
}

} // namespace comfy3d
