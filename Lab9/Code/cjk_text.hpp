/*
 * cjk_text.hpp - FreeType UTF-8 CJK text renderer for OpenCV cv::Mat
 */
#ifndef CJK_TEXT_HPP
#define CJK_TEXT_HPP

#include <ft2build.h>
#include FT_FREETYPE_H

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>

class CjkText {
public:
    CjkText() = default;
    ~CjkText() { release(); }

    CjkText(const CjkText &) = delete;
    CjkText &operator=(const CjkText &) = delete;

    bool init(const char *custom_path = nullptr) {
        release();
        if (FT_Init_FreeType(&ft_) != 0) {
            std::fprintf(stderr, "[CjkText] FT_Init_FreeType failed\n");
            return false;
        }

        const char *candidates[] = {
            custom_path,
            std::getenv("FONT_PATH"),
            "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
            "/usr/share/fonts/opentype/noto/NotoSansCJK-Medium.ttc",
            "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc",
            "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc",
            "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
            "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"
        };

        for (const char *p : candidates) {
            if (!p || !*p) continue;
            if (access(p, R_OK) != 0) continue;
            if (FT_New_Face(ft_, p, 0, &face_) == 0) {
                loaded_ = true;
                std::printf("[CjkText] Loaded font: %s\n", p);
                return true;
            }
        }

        std::fprintf(stderr, "[CjkText] Warning: No CJK font found; falling back to cv::putText\n");
        return false;
    }

    void put(cv::Mat &img, const std::string &utf8, cv::Point origin,
             int px, const cv::Scalar &color) {
        if (img.empty() || img.channels() != 3) return;

        if (!loaded_) {
            cv::putText(img, utf8, {origin.x, origin.y + px},
                        cv::FONT_HERSHEY_SIMPLEX, px / 30.0, color, 2, cv::LINE_AA);
            return;
        }

        if (px != cur_px_) {
            FT_Set_Pixel_Sizes(face_, 0, static_cast<FT_UInt>(px));
            cur_px_ = px;
        }

        int pen_x = origin.x;
        int baseline_y = origin.y + static_cast<int>(px * 0.85f);

        const uint8_t *s = reinterpret_cast<const uint8_t *>(utf8.data());
        size_t len = utf8.size();
        size_t i = 0;

        while (i < len) {
            uint32_t cp = decode_utf8(s, len, i);
            if (FT_Load_Char(face_, cp, FT_LOAD_RENDER) != 0) continue;

            FT_GlyphSlot slot = face_->glyph;
            FT_Bitmap &bm = slot->bitmap;

            int gx = pen_x + slot->bitmap_left;
            int gy = baseline_y - slot->bitmap_top;

            for (unsigned int row = 0; row < bm.rows; ++row) {
                int py = gy + static_cast<int>(row);
                if (py < 0 || py >= img.rows) continue;
                cv::Vec3b *dst = img.ptr<cv::Vec3b>(py);
                const uint8_t *src = bm.buffer + row * bm.pitch;

                for (unsigned int col = 0; col < bm.width; ++col) {
                    int px_x = gx + static_cast<int>(col);
                    if (px_x < 0 || px_x >= img.cols) continue;
                    uint8_t alpha = src[col];
                    if (alpha == 0) continue;
                    float a = alpha / 255.0f;
                    float inv = 1.0f - a;
                    dst[px_x][0] = static_cast<uint8_t>(dst[px_x][0] * inv + color[0] * a);
                    dst[px_x][1] = static_cast<uint8_t>(dst[px_x][1] * inv + color[1] * a);
                    dst[px_x][2] = static_cast<uint8_t>(dst[px_x][2] * inv + color[2] * a);
                }
            }

            pen_x += static_cast<int>(slot->advance.x >> 6);
        }
    }

private:
    FT_Library ft_ = nullptr;
    FT_Face face_ = nullptr;
    bool loaded_ = false;
    int cur_px_ = -1;

    void release() {
        if (face_) {
            FT_Done_Face(face_);
            face_ = nullptr;
        }
        if (ft_) {
            FT_Done_FreeType(ft_);
            ft_ = nullptr;
        }
        loaded_ = false;
        cur_px_ = -1;
    }

    static uint32_t decode_utf8(const uint8_t *s, size_t len, size_t &i) {
        uint8_t c = s[i];
        if (c < 0x80) {
            i += 1;
            return c;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < len) {
            uint32_t cp = ((c & 0x1F) << 6) | (s[i + 1] & 0x3F);
            i += 2;
            return cp;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < len) {
            uint32_t cp = ((c & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F);
            i += 3;
            return cp;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < len) {
            uint32_t cp = ((c & 0x07) << 18) | ((s[i + 1] & 0x3F) << 12) |
                          ((s[i + 2] & 0x3F) << 6) | (s[i + 3] & 0x3F);
            i += 4;
            return cp;
        }
        i += 1;
        return '?';
    }
};

#endif /* CJK_TEXT_HPP */
