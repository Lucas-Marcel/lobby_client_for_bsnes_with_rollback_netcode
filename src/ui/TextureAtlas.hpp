#pragma once

#include <SDL.h>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace client::ui {

/// Holds SDL_Texture handles for UI icons, 22 character avatars, status badges, and country flags.
class TextureAtlas {
public:
    TextureAtlas() = default;
    ~TextureAtlas();

    TextureAtlas(const TextureAtlas&) = delete;
    TextureAtlas& operator=(const TextureAtlas&) = delete;

    /// Loads all PNG icons and uploads embedded avatar/flag bitmaps to the renderer.
    bool init(SDL_Renderer* renderer);

    /// Releases all GPU textures.
    void shutdown();

    SDL_Texture* icon_settings = nullptr;
    SDL_Texture* icon_controller = nullptr;
    SDL_Texture* icon_play_offline = nullptr;
    SDL_Texture* icon_replays = nullptr;
    SDL_Texture* icon_player_settings = nullptr;
    SDL_Texture* icon_roms_folder = nullptr;
    SDL_Texture* icon_spectators = nullptr;
    SDL_Texture* icon_arrow_left = nullptr;
    SDL_Texture* icon_arrow_right = nullptr;
    SDL_Texture* snes_banner = nullptr;
    SDL_Texture* brand_wordmark = nullptr;

    SDL_Texture* status_available = nullptr;
    SDL_Texture* status_unavailable = nullptr;

    SDL_Texture* logo_bsnes = nullptr;
    int logo_bsnes_w = 0;
    int logo_bsnes_h = 0;
    SDL_Texture* logo_banner = nullptr;
    int logo_banner_w = 0;
    int logo_banner_h = 0;

    SDL_Texture* flag(const std::string& country_code) const;

    /// Lazily loads (and caches) a ROM thumbnail PNG from assets/thumbnails/bsnes/<rom_stem>.png.
    SDL_Texture* thumbnail(const std::string& rom_stem) const;

private:
    SDL_Texture* load_png(SDL_Renderer* renderer, const char* path);
    SDL_Texture* create_argb_texture(SDL_Renderer* renderer, const uint32_t* pixels, int w, int h);
    void start_worker();
    void stop_worker();

    SDL_Renderer* m_renderer = nullptr;
    std::unordered_map<std::string, SDL_Texture*> m_flags;
    mutable std::unordered_map<std::string, SDL_Texture*> m_thumbnails;

    mutable std::mutex m_dl_mutex;
    mutable std::condition_variable m_dl_cv;
    std::thread m_dl_thread;
    std::atomic<bool> m_stop_worker{false};
    mutable std::deque<std::string> m_dl_queue;
    mutable std::unordered_set<std::string> m_dl_attempted;
    mutable std::unordered_map<std::string, std::string> m_dl_ready;
};

} // namespace client::ui
