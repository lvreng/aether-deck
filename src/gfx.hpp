#pragma once

#include "app_state.hpp"
#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>
#include <list>
#include <string>
#include <unordered_map>
#include <vector>

namespace aether {

enum class FontRole {
    Display, // DingTalkJinBuTi (geometric display & numerals)
    Body     // regular.ttf (crisp CJK + Latin UI)
};

enum class Align {
    Left,
    Center,
    Right
};

class Gfx {
public:
    Gfx() = default;
    ~Gfx();

    bool init(SDL_Renderer* ren);
    void shutdown();

    SDL_Renderer* renderer() const { return ren_; }

    // Ambient backdrop & glows
    void draw_backdrop(const Theme& th, double t);
    void draw_glow(float cx, float cy, float radius, SDL_Color col, uint8_t alpha);

    // Anti-aliased primitives (SDL 2.0.14 compatible, zero overlap artifacts)
    void fill_rounded_rect(int x, int y, int w, int h, int r, SDL_Color col);
    void stroke_rounded_rect(int x, int y, int w, int h, int r, SDL_Color col, int thick = 1);
    void draw_card(int x, int y, int w, int h, int r, const Theme& th, bool highlighted = false, SDL_Color accent = {0,0,0,0});

    void fill_circle(float cx, float cy, float r, SDL_Color col);
    void stroke_circle(float cx, float cy, float r, float thick, SDL_Color col);
    void draw_arc(float cx, float cy, float r, float thick, float start_deg, float sweep_deg, SDL_Color col);
    void draw_thick_line(float x1, float y1, float x2, float y2, float thick, SDL_Color col);

    // Data viz
    void draw_gauge(float cx, float cy, float r, float value_0_1, SDL_Color fill_col, const Theme& th,
                    const std::string& main_val, const std::string& label);
    void draw_progress_bar(int x, int y, int w, int h, float frac, SDL_Color fill_col, const Theme& th);
    void draw_sparkline(int x, int y, int w, int h,
                        const std::vector<float>& s1, SDL_Color c1,
                        const std::vector<float>& s2, SDL_Color c2,
                        const Theme& th);

    // Procedural crisp Stream Deck icons
    void draw_macro_icon(const std::string& id, float cx, float cy, float size, SDL_Color col, bool alt_state = false);

    // Typography with LRU cache
    void draw_text(const std::string& text, int x, int y, int pt, FontRole role, SDL_Color col,
                   Align align = Align::Left, int max_w = 0);
    int draw_text_wrapped(const std::string& text, int x, int y, int pt, FontRole role, SDL_Color col,
                          int max_w, int line_h, int max_lines = 4);
    int draw_text_scrollable(const std::string& text, int x, int y, int pt, FontRole role, SDL_Color col,
                             int max_w, int line_h, int vis_lines, int scroll_line);
    std::vector<std::string> wrap_text_lines(const std::string& text, int pt, FontRole role,
                                             int max_w, int max_lines = 48);
    int measure_text_w(const std::string& text, int pt, FontRole role);
    void draw_pill_badge(int x, int y, const std::string& text, int pt, SDL_Color bg, SDL_Color fg, int* out_w = nullptr);
    void draw_key_hint(int x, int y, const std::string& key, const std::string& desc, const Theme& th, int* out_w = nullptr);

private:
    struct CachedText {
        SDL_Texture* tex = nullptr;
        int w = 0;
        int h = 0;
        std::list<std::string>::iterator lru_it;
    };

    TTF_Font* get_font(FontRole role, int pt);
    SDL_Texture* make_disc_texture(int size, bool hollow);
    SDL_Texture* make_glow_texture(int size);
    SDL_Texture* make_white_texture();
    const CachedText* get_or_render_text(const std::string& text, int pt, FontRole role);

    SDL_Renderer* ren_ = nullptr;
    SDL_Texture* disc_tex_ = nullptr;
    SDL_Texture* ring_tex_ = nullptr;
    SDL_Texture* glow_tex_ = nullptr;
    SDL_Texture* white_tex_ = nullptr;

    std::string display_font_path_;
    std::string body_font_path_;
    std::unordered_map<int, TTF_Font*> fonts_;

    std::unordered_map<std::string, CachedText> text_cache_;
    std::list<std::string> text_lru_;
    static constexpr size_t MAX_TEXT_CACHE = 512;
};

} // namespace aether
