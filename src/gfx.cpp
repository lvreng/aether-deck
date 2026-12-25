#include "gfx.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sys/stat.h>

namespace aether {

namespace {
constexpr float kPi = 3.14159265358979323846f;

bool path_ok(const char* p) {
    struct stat st{};
    return stat(p, &st) == 0;
}

std::string pick_first_font(const std::vector<const char*>& candidates) {
    for (const char* c : candidates) {
        if (path_ok(c)) return c;
    }
    return "";
}
} // namespace

Gfx::~Gfx() {
    shutdown();
}

bool Gfx::init(SDL_Renderer* ren) {
    ren_ = ren;
    if (TTF_Init() != 0) {
        std::fprintf(stderr, "[GFX] TTF_Init failed: %s\n", TTF_GetError());
        return false;
    }

    display_font_path_ = pick_first_font({
        "/usr/trimui/apps/fn_editor/DingTalkJinBuTi-Regular.ttf",
        "/usr/trimui/res/regular.ttf",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc",
        "/usr/share/fonts/truetype/noto/NotoSansCJK-Bold.ttc",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
    });
    body_font_path_ = pick_first_font({
        "/usr/trimui/res/regular.ttf",
        "/usr/trimui/res/full.ttf",
        "/usr/trimui/apps/fn_editor/DingTalkJinBuTi-Regular.ttf",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"
    });

    disc_tex_ = make_disc_texture(64, false);
    ring_tex_ = make_disc_texture(64, true);
    glow_tex_ = make_glow_texture(128);
    white_tex_ = make_white_texture();
    return disc_tex_ && ring_tex_ && glow_tex_ && white_tex_;
}

void Gfx::shutdown() {
    for (auto& kv : text_cache_) {
        if (kv.second.tex) SDL_DestroyTexture(kv.second.tex);
    }
    text_cache_.clear();
    text_lru_.clear();

    for (auto& kv : fonts_) {
        if (kv.second) TTF_CloseFont(kv.second);
    }
    fonts_.clear();

    if (disc_tex_) { SDL_DestroyTexture(disc_tex_); disc_tex_ = nullptr; }
    if (ring_tex_) { SDL_DestroyTexture(ring_tex_); ring_tex_ = nullptr; }
    if (glow_tex_) { SDL_DestroyTexture(glow_tex_); glow_tex_ = nullptr; }
    if (white_tex_) { SDL_DestroyTexture(white_tex_); white_tex_ = nullptr; }
    TTF_Quit();
}

SDL_Texture* Gfx::make_white_texture() {
    SDL_Surface* surf = SDL_CreateRGBSurfaceWithFormat(0, 4, 4, 32, SDL_PIXELFORMAT_RGBA32);
    if (!surf) return nullptr;
    SDL_FillRect(surf, nullptr, SDL_MapRGBA(surf->format, 255, 255, 255, 255));
    SDL_Texture* tex = SDL_CreateTextureFromSurface(ren_, surf);
    SDL_FreeSurface(surf);
    if (tex) SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    return tex;
}

SDL_Texture* Gfx::make_disc_texture(int size, bool hollow) {
    SDL_Surface* surf = SDL_CreateRGBSurfaceWithFormat(0, size, size, 32, SDL_PIXELFORMAT_RGBA32);
    if (!surf) return nullptr;
    auto* px = static_cast<uint32_t*>(surf->pixels);
    float half = size * 0.5f;
    float outer_r = half - 1.0f;
    float inner_r = hollow ? (outer_r - 3.6f) : -10.0f;

    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            float dx = (x + 0.5f) - half;
            float dy = (y + 0.5f) - half;
            float d = std::sqrt(dx * dx + dy * dy);
            float a_out = std::clamp(outer_r + 0.7f - d, 0.0f, 1.0f);
            float a_in = hollow ? std::clamp(d - (inner_r - 0.7f), 0.0f, 1.0f) : 1.0f;
            uint8_t a = static_cast<uint8_t>(a_out * a_in * 255.0f);
            px[y * (surf->pitch / 4) + x] = SDL_MapRGBA(surf->format, 255, 255, 255, a);
        }
    }
    SDL_Texture* tex = SDL_CreateTextureFromSurface(ren_, surf);
    SDL_FreeSurface(surf);
    if (tex) SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    return tex;
}

SDL_Texture* Gfx::make_glow_texture(int size) {
    SDL_Surface* surf = SDL_CreateRGBSurfaceWithFormat(0, size, size, 32, SDL_PIXELFORMAT_RGBA32);
    if (!surf) return nullptr;
    auto* px = static_cast<uint32_t*>(surf->pixels);
    float half = size * 0.5f;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            float dx = ((x + 0.5f) - half) / half;
            float dy = ((y + 0.5f) - half) / half;
            float r = std::sqrt(dx * dx + dy * dy);
            float g = 0.0f;
            if (r < 1.0f) {
                float u = 1.0f - r;
                g = u * u * u;
            }
            uint8_t a = static_cast<uint8_t>(g * 255.0f);
            px[y * (surf->pitch / 4) + x] = SDL_MapRGBA(surf->format, 255, 255, 255, a);
        }
    }
    SDL_Texture* tex = SDL_CreateTextureFromSurface(ren_, surf);
    SDL_FreeSurface(surf);
    if (tex) SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_ADD);
    return tex;
}

TTF_Font* Gfx::get_font(FontRole role, int pt) {
    int key = (static_cast<int>(role) << 10) | pt;
    auto it = fonts_.find(key);
    if (it != fonts_.end()) return it->second;
    const std::string& path = (role == FontRole::Display) ? display_font_path_ : body_font_path_;
    if (path.empty()) return nullptr;
    TTF_Font* f = TTF_OpenFont(path.c_str(), pt);
    fonts_[key] = f;
    return f;
}

const Gfx::CachedText* Gfx::get_or_render_text(const std::string& text, int pt, FontRole role) {
    if (text.empty()) return nullptr;
    std::string key = std::to_string(static_cast<int>(role)) + ":" + std::to_string(pt) + ":" + text;
    auto it = text_cache_.find(key);
    if (it != text_cache_.end()) {
        text_lru_.splice(text_lru_.begin(), text_lru_, it->second.lru_it);
        return &it->second;
    }

    TTF_Font* font = get_font(role, pt);
    if (!font) return nullptr;
    SDL_Color white{255, 255, 255, 255};
    SDL_Surface* surf = TTF_RenderUTF8_Blended(font, text.c_str(), white);
    if (!surf) return nullptr;
    SDL_Texture* tex = SDL_CreateTextureFromSurface(ren_, surf);
    int w = surf->w;
    int h = surf->h;
    SDL_FreeSurface(surf);
    if (!tex) return nullptr;
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);

    if (text_cache_.size() >= MAX_TEXT_CACHE && !text_lru_.empty()) {
        std::string evict = text_lru_.back();
        text_lru_.pop_back();
        auto eit = text_cache_.find(evict);
        if (eit != text_cache_.end()) {
            if (eit->second.tex) SDL_DestroyTexture(eit->second.tex);
            text_cache_.erase(eit);
        }
    }

    text_lru_.push_front(key);
    CachedText ct;
    ct.tex = tex;
    ct.w = w;
    ct.h = h;
    ct.lru_it = text_lru_.begin();
    auto res = text_cache_.emplace(std::move(key), ct);
    return &res.first->second;
}

int Gfx::measure_text_w(const std::string& text, int pt, FontRole role) {
    if (text.empty()) return 0;
    TTF_Font* font = get_font(role, pt);
    if (!font) return 0;
    int w = 0, h = 0;
    if (TTF_SizeUTF8(font, text.c_str(), &w, &h) == 0) return w;
    return 0;
}

void Gfx::draw_text(const std::string& text, int x, int y, int pt, FontRole role, SDL_Color col,
                    Align align, int max_w) {
    if (text.empty()) return;
    std::string str = text;
    const CachedText* ct = get_or_render_text(str, pt, role);
    if (!ct) return;

    if (max_w > 0 && ct->w > max_w) {
        // Binary shrink by codepoints for clean UTF-8 ellipsis
        size_t chars = str.size();
        size_t lo = 1, hi = chars;
        std::string best = utf8_trunc(str, 2);
        while (lo <= hi) {
            size_t mid = (lo + hi) / 2;
            std::string cand = utf8_trunc(str, mid);
            int cw = measure_text_w(cand, pt, role);
            if (cw <= max_w) {
                best = cand;
                lo = mid + 1;
            } else {
                if (mid == 0) break;
                hi = mid - 1;
            }
        }
        ct = get_or_render_text(best, pt, role);
        if (!ct) return;
    }

    int dx = x;
    if (align == Align::Center) dx = x - ct->w / 2;
    else if (align == Align::Right) dx = x - ct->w;

    SDL_SetTextureColorMod(ct->tex, col.r, col.g, col.b);
    SDL_SetTextureAlphaMod(ct->tex, col.a);
    SDL_Rect dst{dx, y, ct->w, ct->h};
    SDL_RenderCopy(ren_, ct->tex, nullptr, &dst);
}

int Gfx::draw_text_wrapped(const std::string& text, int x, int y, int pt, FontRole role, SDL_Color col,
                           int max_w, int line_h, int max_lines) {
    if (text.empty() || max_w <= 20 || max_lines <= 0) return 0;
    std::vector<std::string> lines;
    std::string cur;
    size_t i = 0;
    while (i < text.size() && static_cast<int>(lines.size()) < max_lines) {
        if (text[i] == '\n') {
            lines.push_back(cur);
            cur.clear();
            ++i;
            continue;
        }
        unsigned char c = static_cast<unsigned char>(text[i]);
        size_t len = (c < 0x80) ? 1 : ((c & 0xE0) == 0xC0 ? 2 : ((c & 0xF0) == 0xE0 ? 3 : 4));
        if (i + len > text.size()) break;
        std::string cp = text.substr(i, len);
        std::string cand = cur + cp;
        if (!cur.empty() && measure_text_w(cand, pt, role) > max_w) {
            lines.push_back(cur);
            cur = (cp == " ") ? "" : cp;
        } else {
            cur = std::move(cand);
        }
        i += len;
    }
    if (!cur.empty() && static_cast<int>(lines.size()) < max_lines) {
        lines.push_back(cur);
    }
    bool truncated = (i < text.size());
    for (size_t li = 0; li < lines.size(); ++li) {
        std::string s = lines[li];
        if (truncated && li + 1 == lines.size()) {
            s = utf8_trunc(s, std::max<size_t>(2, s.size() > 3 ? s.size() - 1 : 2)) + "…";
        }
        draw_text(s, x, y + static_cast<int>(li) * line_h, pt, role, col, Align::Left, max_w);
    }
    return static_cast<int>(lines.size());
}

std::vector<std::string> Gfx::wrap_text_lines(const std::string& text, int pt, FontRole role,
                                              int max_w, int max_lines) {
    std::vector<std::string> lines;
    if (text.empty() || max_w <= 20 || max_lines <= 0) return lines;
    std::string cur;
    size_t i = 0;
    while (i < text.size() && static_cast<int>(lines.size()) < max_lines) {
        if (text[i] == '\n') {
            lines.push_back(cur);
            cur.clear();
            ++i;
            continue;
        }
        unsigned char c = static_cast<unsigned char>(text[i]);
        size_t len = (c < 0x80) ? 1 : ((c & 0xE0) == 0xC0 ? 2 : ((c & 0xF0) == 0xE0 ? 3 : 4));
        if (i + len > text.size()) break;
        std::string cp = text.substr(i, len);
        std::string cand = cur + cp;
        if (!cur.empty() && measure_text_w(cand, pt, role) > max_w) {
            lines.push_back(cur);
            cur = (cp == " ") ? "" : cp;
        } else {
            cur = std::move(cand);
        }
        i += len;
    }
    if (!cur.empty() && static_cast<int>(lines.size()) < max_lines) lines.push_back(cur);
    if (i < text.size() && !lines.empty()) {
        std::string& last = lines.back();
        if (last.size() > 3) last = utf8_trunc(last, last.size() - 1) + "…";
    }
    return lines;
}

int Gfx::draw_text_scrollable(const std::string& text, int x, int y, int pt, FontRole role, SDL_Color col,
                              int max_w, int line_h, int vis_lines, int scroll_line) {
    if (text.empty() || max_w <= 20 || vis_lines <= 0) return 0;
    std::vector<std::string> lines;
    std::string cur;
    size_t i = 0;
    while (i < text.size() && lines.size() < 120) {
        if (text[i] == '\n') {
            lines.push_back(cur);
            cur.clear();
            ++i;
            continue;
        }
        unsigned char c = static_cast<unsigned char>(text[i]);
        size_t len = (c < 0x80) ? 1 : ((c & 0xE0) == 0xC0 ? 2 : ((c & 0xF0) == 0xE0 ? 3 : 4));
        if (i + len > text.size()) break;
        std::string cp = text.substr(i, len);
        std::string cand = cur + cp;
        if (!cur.empty() && measure_text_w(cand, pt, role) > max_w) {
            lines.push_back(cur);
            cur = (cp == " ") ? "" : cp;
        } else {
            cur = std::move(cand);
        }
        i += len;
    }
    if (!cur.empty() && lines.size() < 120) lines.push_back(cur);

    int total = static_cast<int>(lines.size());
    int max_sc = std::max(0, total - vis_lines);
    int sc = std::clamp(scroll_line, 0, max_sc);
    int drawn = 0;
    for (int li = sc; li < total && drawn < vis_lines; ++li, ++drawn) {
        draw_text(lines[li], x, y + drawn * line_h, pt, role, col, Align::Left, max_w);
    }
    return total;
}

void Gfx::draw_backdrop(const Theme& th, double t) {
    // Explicit clear first (prevents Mali GLES2 artifacts)
    SDL_SetRenderDrawColor(ren_, th.bg_top.r, th.bg_top.g, th.bg_top.b, 255);
    SDL_RenderClear(ren_);

    // Smooth vertical background bands (16 wide bands = silky & ultra-fast)
    constexpr int BANDS = 24;
    int bh = (SCREEN_H + BANDS - 1) / BANDS;
    SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_NONE);
    for (int i = 0; i < BANDS; ++i) {
        float u = static_cast<float>(i) / static_cast<float>(BANDS - 1);
        SDL_Color c = lerp_color(th.bg_top, th.bg_bottom, u);
        SDL_SetRenderDrawColor(ren_, c.r, c.g, c.b, 255);
        SDL_Rect r{0, i * bh, SCREEN_W, bh + 1};
        SDL_RenderFillRect(ren_, &r);
    }
    SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_BLEND);

    // Subtle drifting ambient aurora orbs
    float ox1 = 220.0f + std::sin(t * 0.27) * 90.0f;
    float oy1 = 240.0f + std::cos(t * 0.19) * 60.0f;
    float ox2 = 820.0f + std::cos(t * 0.23) * 80.0f;
    float oy2 = 540.0f + std::sin(t * 0.31) * 70.0f;
    if (!th.light) {
        draw_glow(ox1, oy1, 360.0f, th.accent, 34);
        draw_glow(ox2, oy2, 340.0f, th.accent2, 28);
    }

    // Fine telemetry dot grid (ultra-subtle depth texture)
    SDL_SetRenderDrawColor(ren_, th.border.r, th.border.g, th.border.b, th.light ? 50 : 34);
    for (int gx = 32; gx < SCREEN_W; gx += 48) {
        for (int gy = 72; gy < SCREEN_H - 48; gy += 48) {
            SDL_RenderDrawPoint(ren_, gx, gy);
        }
    }
}

void Gfx::draw_glow(float cx, float cy, float radius, SDL_Color col, uint8_t alpha) {
    if (!glow_tex_ || alpha == 0 || radius <= 0.0f) return;
    SDL_SetTextureColorMod(glow_tex_, col.r, col.g, col.b);
    SDL_SetTextureAlphaMod(glow_tex_, alpha);
    SDL_Rect dst{
        static_cast<int>(cx - radius),
        static_cast<int>(cy - radius),
        static_cast<int>(radius * 2.0f),
        static_cast<int>(radius * 2.0f)
    };
    SDL_RenderCopy(ren_, glow_tex_, nullptr, &dst);
}

void Gfx::fill_rounded_rect(int x, int y, int w, int h, int r, SDL_Color col) {
    if (w <= 0 || h <= 0 || col.a == 0) return;
    r = std::min(r, std::min(w, h) / 2);
    SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(ren_, col.r, col.g, col.b, col.a);

    if (r <= 1) {
        SDL_Rect rect{x, y, w, h};
        SDL_RenderFillRect(ren_, &rect);
        return;
    }

    // 3 non-overlapping body rects
    SDL_Rect mid{x, y + r, w, h - 2 * r};
    SDL_Rect top{x + r, y, w - 2 * r, r};
    SDL_Rect bot{x + r, y + h - r, w - 2 * r, r};
    if (mid.h > 0) SDL_RenderFillRect(ren_, &mid);
    if (top.w > 0) {
        SDL_RenderFillRect(ren_, &top);
        SDL_RenderFillRect(ren_, &bot);
    }

    // 4 non-overlapping anti-aliased disc quadrants
    SDL_SetTextureColorMod(disc_tex_, col.r, col.g, col.b);
    SDL_SetTextureAlphaMod(disc_tex_, col.a);
    SDL_Rect s_tl{0, 0, 32, 32}, s_tr{32, 0, 32, 32}, s_bl{0, 32, 32, 32}, s_br{32, 32, 32, 32};
    SDL_Rect d_tl{x, y, r, r};
    SDL_Rect d_tr{x + w - r, y, r, r};
    SDL_Rect d_bl{x, y + h - r, r, r};
    SDL_Rect d_br{x + w - r, y + h - r, r, r};
    SDL_RenderCopy(ren_, disc_tex_, &s_tl, &d_tl);
    SDL_RenderCopy(ren_, disc_tex_, &s_tr, &d_tr);
    SDL_RenderCopy(ren_, disc_tex_, &s_bl, &d_bl);
    SDL_RenderCopy(ren_, disc_tex_, &s_br, &d_br);
}

void Gfx::stroke_rounded_rect(int x, int y, int w, int h, int r, SDL_Color col, int thick) {
    if (w <= 0 || h <= 0 || col.a == 0) return;
    r = std::min(r, std::min(w, h) / 2);
    SDL_SetRenderDrawBlendMode(ren_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(ren_, col.r, col.g, col.b, col.a);

    if (r <= 2) {
        for (int i = 0; i < thick; ++i) {
            SDL_Rect rc{x + i, y + i, w - 2 * i, h - 2 * i};
            SDL_RenderDrawRect(ren_, &rc);
        }
        return;
    }

    // 4 straight edge bars
    SDL_Rect e_top{x + r, y, w - 2 * r, thick};
    SDL_Rect e_bot{x + r, y + h - thick, w - 2 * r, thick};
    SDL_Rect e_lft{x, y + r, thick, h - 2 * r};
    SDL_Rect e_rgt{x + w - thick, y + r, thick, h - 2 * r};
    if (e_top.w > 0) { SDL_RenderFillRect(ren_, &e_top); SDL_RenderFillRect(ren_, &e_bot); }
    if (e_lft.h > 0) { SDL_RenderFillRect(ren_, &e_lft); SDL_RenderFillRect(ren_, &e_rgt); }

    SDL_SetTextureColorMod(ring_tex_, col.r, col.g, col.b);
    SDL_SetTextureAlphaMod(ring_tex_, col.a);
    SDL_Rect s_tl{0, 0, 32, 32}, s_tr{32, 0, 32, 32}, s_bl{0, 32, 32, 32}, s_br{32, 32, 32, 32};
    SDL_Rect d_tl{x, y, r, r};
    SDL_Rect d_tr{x + w - r, y, r, r};
    SDL_Rect d_bl{x, y + h - r, r, r};
    SDL_Rect d_br{x + w - r, y + h - r, r, r};
    SDL_RenderCopy(ren_, ring_tex_, &s_tl, &d_tl);
    SDL_RenderCopy(ren_, ring_tex_, &s_tr, &d_tr);
    SDL_RenderCopy(ren_, ring_tex_, &s_bl, &d_bl);
    SDL_RenderCopy(ren_, ring_tex_, &s_br, &d_br);
}

void Gfx::draw_card(int x, int y, int w, int h, int r, const Theme& th, bool highlighted, SDL_Color accent) {
    // Soft shadow for depth
    if (th.light) {
        fill_rounded_rect(x + 2, y + 4, w, h, r, {15, 23, 42, 22});
    } else {
        fill_rounded_rect(x + 2, y + 5, w, h, r, {0, 0, 0, 88});
    }

    SDL_Color fill = highlighted ? th.panel_hi : th.panel;
    fill_rounded_rect(x, y, w, h, r, fill);

    // Subtle top edge highlight line (glass catchlight)
    SDL_Color catchlight = th.light ? SDL_Color{255, 255, 255, 200} : SDL_Color{255, 255, 255, 22};
    SDL_SetRenderDrawColor(ren_, catchlight.r, catchlight.g, catchlight.b, catchlight.a);
    SDL_Rect hl{x + r, y + 1, std::max(0, w - 2 * r), 1};
    SDL_RenderFillRect(ren_, &hl);

    SDL_Color brd = highlighted ? (accent.a > 0 ? accent : th.accent) : th.border;
    stroke_rounded_rect(x, y, w, h, r, brd, highlighted ? 2 : 1);
}

void Gfx::fill_circle(float cx, float cy, float r, SDL_Color col) {
    if (r <= 0.0f || col.a == 0) return;
    SDL_SetTextureColorMod(disc_tex_, col.r, col.g, col.b);
    SDL_SetTextureAlphaMod(disc_tex_, col.a);
    SDL_Rect dst{
        static_cast<int>(std::round(cx - r)),
        static_cast<int>(std::round(cy - r)),
        static_cast<int>(std::round(r * 2.0f)),
        static_cast<int>(std::round(r * 2.0f))
    };
    SDL_RenderCopy(ren_, disc_tex_, nullptr, &dst);
}

void Gfx::stroke_circle(float cx, float cy, float r, float thick, SDL_Color col) {
    draw_arc(cx, cy, r, thick, 0.0f, 360.0f, col);
}

void Gfx::draw_arc(float cx, float cy, float r, float thick, float start_deg, float sweep_deg, SDL_Color col) {
    if (r <= 1.0f || std::fabs(sweep_deg) < 0.5f || col.a == 0) return;
    float arc_len = std::fabs(sweep_deg) * (kPi / 180.0f) * r;
    float step_px = std::max(1.8f, thick * 0.38f);
    int steps = std::max(6, std::min(180, static_cast<int>(arc_len / step_px)));

    SDL_SetTextureColorMod(disc_tex_, col.r, col.g, col.b);
    SDL_SetTextureAlphaMod(disc_tex_, col.a);
    float rad = thick * 0.5f;
    int sz = std::max(2, static_cast<int>(std::round(thick)));

    for (int i = 0; i <= steps; ++i) {
        float u = static_cast<float>(i) / static_cast<float>(steps);
        float ang = (start_deg + sweep_deg * u) * (kPi / 180.0f);
        float px = cx + std::cos(ang) * r;
        float py = cy + std::sin(ang) * r;
        SDL_Rect dst{
            static_cast<int>(std::round(px - rad)),
            static_cast<int>(std::round(py - rad)),
            sz, sz
        };
        SDL_RenderCopy(ren_, disc_tex_, nullptr, &dst);
    }
}

void Gfx::draw_thick_line(float x1, float y1, float x2, float y2, float thick, SDL_Color col) {
    if (col.a == 0) return;
    float dx = x2 - x1;
    float dy = y2 - y1;
    float len = std::sqrt(dx * dx + dy * dy);
    if (len < 0.5f) return;

    if (thick <= 1.25f) {
        SDL_SetRenderDrawColor(ren_, col.r, col.g, col.b, col.a);
        SDL_RenderDrawLine(ren_, static_cast<int>(x1), static_cast<int>(y1),
                           static_cast<int>(x2), static_cast<int>(y2));
        return;
    }

    float angle_deg = std::atan2(dy, dx) * (180.0f / kPi);
    SDL_SetTextureColorMod(white_tex_, col.r, col.g, col.b);
    SDL_SetTextureAlphaMod(white_tex_, col.a);
    SDL_Rect dst{
        static_cast<int>(std::round((x1 + x2) * 0.5f - len * 0.5f)),
        static_cast<int>(std::round((y1 + y2) * 0.5f - thick * 0.5f)),
        std::max(1, static_cast<int>(std::round(len))),
        std::max(1, static_cast<int>(std::round(thick)))
    };
    SDL_RenderCopyEx(ren_, white_tex_, nullptr, &dst, angle_deg, nullptr, SDL_FLIP_NONE);
}

void Gfx::draw_gauge(float cx, float cy, float r, float value_0_1, SDL_Color fill_col, const Theme& th,
                     const std::string& main_val, const std::string& label) {
    value_0_1 = std::clamp(value_0_1, 0.0f, 1.0f);
    SDL_Color track = th.light ? SDL_Color{214, 224, 238, 255} : SDL_Color{34, 48, 72, 220};
    draw_arc(cx, cy, r, 8.0f, 135.0f, 270.0f, track);
    if (value_0_1 > 0.01f) {
        if (!th.light) draw_glow(cx, cy, r * 1.15f, fill_col, 32);
        draw_arc(cx, cy, r, 8.0f, 135.0f, 270.0f * value_0_1, fill_col);
    }
    draw_text(main_val, static_cast<int>(cx), static_cast<int>(cy - 15), 22, FontRole::Display, th.text, Align::Center);
    draw_text(label, static_cast<int>(cx), static_cast<int>(cy + 13), 12, FontRole::Body, th.text_dim, Align::Center);
}

void Gfx::draw_progress_bar(int x, int y, int w, int h, float frac, SDL_Color fill_col, const Theme& th) {
    frac = std::clamp(frac, 0.0f, 1.0f);
    SDL_Color track = th.light ? SDL_Color{216, 226, 240, 255} : SDL_Color{30, 44, 68, 230};
    int r = h / 2;
    fill_rounded_rect(x, y, w, h, r, track);
    int fw = static_cast<int>(w * frac);
    if (fw > 2) {
        fill_rounded_rect(x, y, std::max(h, fw), h, r, fill_col);
    }
}

void Gfx::draw_sparkline(int x, int y, int w, int h,
                         const std::vector<float>& s1, SDL_Color c1,
                         const std::vector<float>& s2, SDL_Color c2,
                         const Theme& th) {
    // Subtle baseline grid
    SDL_SetRenderDrawColor(ren_, th.border.r, th.border.g, th.border.b, 60);
    for (int i = 0; i <= 2; ++i) {
        int gy = y + (h * i) / 2;
        SDL_RenderDrawLine(ren_, x, gy, x + w, gy);
    }

    auto plot = [&](const std::vector<float>& vals, SDL_Color col, bool fill_under) {
        if (vals.size() < 2) return;
        size_t n = vals.size();
        for (size_t i = 0; i + 1 < n; ++i) {
            float x0 = x + static_cast<float>(i) / static_cast<float>(n - 1) * w;
            float x1 = x + static_cast<float>(i + 1) / static_cast<float>(n - 1) * w;
            float v0 = std::clamp(vals[i], 0.0f, 100.0f) / 100.0f;
            float v1 = std::clamp(vals[i + 1], 0.0f, 100.0f) / 100.0f;
            float y0 = y + h - v0 * (h - 4) - 2;
            float y1 = y + h - v1 * (h - 4) - 2;
            if (fill_under) {
                SDL_SetRenderDrawColor(ren_, col.r, col.g, col.b, th.light ? 26 : 30);
                int ix = static_cast<int>(x0);
                int iw = std::max(1, static_cast<int>(x1 - x0) + 1);
                int iy = static_cast<int>(std::min(y0, y1));
                SDL_Rect bar{ix, iy, iw, (y + h) - iy};
                SDL_RenderFillRect(ren_, &bar);
            }
            draw_thick_line(x0, y0, x1, y1, 2.2f, col);
        }
    };
    plot(s2, c2, false);
    plot(s1, c1, true);
}

void Gfx::draw_macro_icon(const std::string& id, float cx, float cy, float size, SDL_Color col, bool alt_state) {
    float r = size * 0.44f;
    if (id == "refresh") {
        draw_arc(cx, cy, r, 3.2f, -35.0f, 290.0f, col);
        draw_thick_line(cx + r * 0.65f, cy - r * 0.72f, cx + r * 0.92f, cy - r * 0.22f, 3.0f, col);
        draw_thick_line(cx + r * 0.92f, cy - r * 0.22f, cx + r * 0.40f, cy - r * 0.25f, 3.0f, col);
    } else if (id == "notify_pc") {
        draw_arc(cx, cy - 2, r * 0.65f, 3.0f, 180.0f, 180.0f, col);
        draw_thick_line(cx - r * 0.65f, cy - 2, cx - r * 0.80f, cy + r * 0.55f, 3.0f, col);
        draw_thick_line(cx + r * 0.65f, cy - 2, cx + r * 0.80f, cy + r * 0.55f, 3.0f, col);
        draw_thick_line(cx - r * 0.85f, cy + r * 0.55f, cx + r * 0.85f, cy + r * 0.55f, 3.0f, col);
        fill_circle(cx, cy + r * 0.80f, 3.5f, col);
    } else if (id == "toggle_mute") {
        // Speaker cone
        draw_thick_line(cx - r * 0.75f, cy - r * 0.30f, cx - r * 0.30f, cy - r * 0.30f, 3.0f, col);
        draw_thick_line(cx - r * 0.75f, cy + r * 0.30f, cx - r * 0.30f, cy + r * 0.30f, 3.0f, col);
        draw_thick_line(cx - r * 0.75f, cy - r * 0.30f, cx - r * 0.75f, cy + r * 0.30f, 3.0f, col);
        draw_thick_line(cx - r * 0.30f, cy - r * 0.30f, cx + r * 0.20f, cy - r * 0.72f, 3.0f, col);
        draw_thick_line(cx - r * 0.30f, cy + r * 0.30f, cx + r * 0.20f, cy + r * 0.72f, 3.0f, col);
        draw_thick_line(cx + r * 0.20f, cy - r * 0.72f, cx + r * 0.20f, cy + r * 0.72f, 3.0f, col);
        if (alt_state) {
            draw_thick_line(cx + r * 0.45f, cy - r * 0.35f, cx + r * 0.95f, cy + r * 0.35f, 3.2f, {251, 113, 133, 255});
            draw_thick_line(cx + r * 0.95f, cy - r * 0.35f, cx + r * 0.45f, cy + r * 0.35f, 3.2f, {251, 113, 133, 255});
        } else {
            draw_arc(cx + r * 0.25f, cy, r * 0.45f, 2.6f, -50.0f, 100.0f, col);
            draw_arc(cx + r * 0.25f, cy, r * 0.75f, 2.6f, -55.0f, 110.0f, col);
        }
    } else if (id == "dgx_probe") {
        // Lightning / Spark cluster icon
        draw_thick_line(cx + r * 0.15f, cy - r * 0.95f, cx - r * 0.45f, cy + r * 0.05f, 3.4f, col);
        draw_thick_line(cx - r * 0.45f, cy + r * 0.05f, cx + r * 0.35f, cy + r * 0.05f, 3.4f, col);
        draw_thick_line(cx + r * 0.35f, cy + r * 0.05f, cx - r * 0.15f, cy + r * 0.95f, 3.4f, col);
    } else if (id == "pomodoro_toggle") {
        stroke_circle(cx, cy + 2, r * 0.78f, 3.0f, col);
        draw_thick_line(cx - r * 0.30f, cy - r * 0.92f, cx + r * 0.30f, cy - r * 0.92f, 3.0f, col);
        draw_thick_line(cx, cy + 2, cx, cy - r * 0.35f, 3.0f, col);
        draw_thick_line(cx, cy + 2, cx + r * 0.40f, cy + r * 0.22f, 3.0f, col);
    } else if (id == "led_cycle") {
        for (int i = 0; i < 6; ++i) {
            float a = i * (kPi / 3.0f);
            SDL_Color rc = hsv_to_rgb(i * 60.0f, 0.9f, 1.0f);
            fill_circle(cx + std::cos(a) * r * 0.65f, cy + std::sin(a) * r * 0.65f, 4.5f, rc);
        }
        fill_circle(cx, cy, 4.0f, col);
    } else if (id == "snapshot_pc") {
        stroke_rounded_rect(static_cast<int>(cx - r * 0.68f), static_cast<int>(cy - r * 0.85f),
                            static_cast<int>(r * 1.36f), static_cast<int>(r * 1.70f), 4, col, 2);
        draw_thick_line(cx - r * 0.35f, cy - r * 0.30f, cx + r * 0.35f, cy - r * 0.30f, 2.5f, col);
        draw_thick_line(cx - r * 0.35f, cy + r * 0.05f, cx + r * 0.35f, cy + r * 0.05f, 2.5f, col);
        draw_thick_line(cx - r * 0.35f, cy + r * 0.40f, cx + r * 0.15f, cy + r * 0.40f, 2.5f, col);
    } else if (id == "haptic_test") {
        stroke_rounded_rect(static_cast<int>(cx - r * 0.35f), static_cast<int>(cy - r * 0.65f),
                            static_cast<int>(r * 0.70f), static_cast<int>(r * 1.30f), 5, col, 2);
        draw_arc(cx - r * 0.45f, cy, r * 0.45f, 2.5f, 130.0f, 100.0f, col);
        draw_arc(cx + r * 0.45f, cy, r * 0.45f, 2.5f, -50.0f, 100.0f, col);
    } else {
        // Shield check / clear alerts
        draw_thick_line(cx, cy - r * 0.85f, cx + r * 0.72f, cy - r * 0.45f, 2.8f, col);
        draw_thick_line(cx + r * 0.72f, cy - r * 0.45f, cx + r * 0.55f, cy + r * 0.35f, 2.8f, col);
        draw_thick_line(cx + r * 0.55f, cy + r * 0.35f, cx, cy + r * 0.85f, 2.8f, col);
        draw_thick_line(cx, cy + r * 0.85f, cx - r * 0.55f, cy + r * 0.35f, 2.8f, col);
        draw_thick_line(cx - r * 0.55f, cy + r * 0.35f, cx - r * 0.72f, cy - r * 0.45f, 2.8f, col);
        draw_thick_line(cx - r * 0.72f, cy - r * 0.45f, cx, cy - r * 0.85f, 2.8f, col);
        draw_thick_line(cx - r * 0.28f, cy + 2, cx - r * 0.05f, cy + r * 0.25f, 3.0f, col);
        draw_thick_line(cx - r * 0.05f, cy + r * 0.25f, cx + r * 0.34f, cy - r * 0.20f, 3.0f, col);
    }
}

void Gfx::draw_pill_badge(int x, int y, const std::string& text, int pt, SDL_Color bg, SDL_Color fg, int* out_w) {
    int tw = measure_text_w(text, pt, FontRole::Body);
    int ph = pt + 10;
    int pw = tw + 18;
    fill_rounded_rect(x, y, pw, ph, ph / 2, bg);
    draw_text(text, x + 9, y + 4, pt, FontRole::Body, fg, Align::Left);
    if (out_w) *out_w = pw;
}

void Gfx::draw_key_hint(int x, int y, const std::string& key, const std::string& desc, const Theme& th, int* out_w) {
    int kw = measure_text_w(key, 12, FontRole::Display);
    int cap_w = std::max(26, kw + 14);
    SDL_Color cap_bg = th.light ? SDL_Color{226, 234, 246, 255} : SDL_Color{28, 42, 66, 240};
    fill_rounded_rect(x, y, cap_w, 24, 6, cap_bg);
    stroke_rounded_rect(x, y, cap_w, 24, 6, th.border, 1);
    draw_text(key, x + cap_w / 2, y + 4, 12, FontRole::Display, th.accent, Align::Center);

    int dw = measure_text_w(desc, 13, FontRole::Body);
    draw_text(desc, x + cap_w + 7, y + 3, 13, FontRole::Body, th.text_dim, Align::Left);
    if (out_w) *out_w = cap_w + 7 + dw + 16;
}

} // namespace aether
