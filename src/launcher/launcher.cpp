// The launcher: a small window to pick the disc image, the game's options and the controls (keyboard, mouse,
// joysticks, for two players), then it starts the game with them. Everything is kept in <data>/config.ini; the game reads
// the controls from that file itself (src/platform/bindings.cpp) and takes the options on its command line.
//
// The window redraws only when something happens, so it costs nothing while it waits.
#include <SDL.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#else
#include <sys/wait.h>
#endif
#if !defined(_WIN32) && !defined(__APPLE__)
#include <fontconfig/fontconfig.h>
#endif

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

#include "bindings.h"
#include "host.h"
#include "joysticks.h"

using namespace vs2;

namespace {

constexpr int kWidth = 960, kHeight = 720;

struct Colour {
    Uint8 r, g, b;
};
constexpr Colour kBackground{16, 20, 28}, kPanel{28, 34, 46}, kRowColour{34, 42, 58}, kSelected{46, 84, 150};
constexpr Colour kText{232, 236, 244}, kDim{150, 160, 178}, kAccent{255, 200, 60}, kGo{44, 150, 84}, kError{240, 104, 104};

SDL_Window* g_window = nullptr;
SDL_Renderer* g_renderer = nullptr;
FT_Library g_freetype = nullptr;

// ---------------------------------------------------------------------------
// Text: FreeType glyphs kept as textures.
std::vector<uint32_t> code_points(const std::string& utf8) {
    std::vector<uint32_t> out;
    for (size_t i = 0; i < utf8.size();) {
        const unsigned char c = (unsigned char)utf8[i];
        int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        uint32_t cp = extra == 3 ? c & 0x07 : extra == 2 ? c & 0x0F : extra == 1 ? c & 0x1F : c;
        ++i;
        for (; extra > 0 && i < utf8.size(); --extra, ++i) cp = (cp << 6) | ((unsigned char)utf8[i] & 0x3F);
        out.push_back(cp);
    }
    return out;
}

class Font {
public:
    bool open(const std::string& path, int pixels) {
        if (FT_New_Face(g_freetype, path.c_str(), 0, &face_) != 0) return false;
        FT_Set_Pixel_Sizes(face_, 0, pixels);
        ascent_ = (int)(face_->size->metrics.ascender >> 6);
        height_ = (int)(face_->size->metrics.height >> 6);
        return true;
    }
    int line_height() const { return height_; }
    int width(const std::string& utf8) {
        int w = 0;
        for (uint32_t cp : code_points(utf8)) w += glyph(cp).advance;
        return w;
    }
    // Draws with its top at y; returns the x after the text.
    int draw(int x, int y, const std::string& utf8, Colour colour) {
        for (uint32_t cp : code_points(utf8)) {
            const Glyph& g = glyph(cp);
            if (g.texture) {
                SDL_SetTextureColorMod(g.texture, colour.r, colour.g, colour.b);
                const SDL_Rect dst{x + g.left, y + ascent_ - g.top, g.w, g.h};
                SDL_RenderCopy(g_renderer, g.texture, nullptr, &dst);
            }
            x += g.advance;
        }
        return x;
    }

private:
    struct Glyph {
        SDL_Texture* texture = nullptr;
        int w = 0, h = 0, left = 0, top = 0, advance = 0;
    };
    const Glyph& glyph(uint32_t cp) {
        const auto found = glyphs_.find(cp);
        if (found != glyphs_.end()) return found->second;
        Glyph g;
        if (face_ && FT_Load_Char(face_, cp, FT_LOAD_RENDER) == 0) {
            const FT_GlyphSlot slot = face_->glyph;
            g.w = (int)slot->bitmap.width;
            g.h = (int)slot->bitmap.rows;
            g.left = slot->bitmap_left;
            g.top = slot->bitmap_top;
            g.advance = (int)(slot->advance.x >> 6);
            if (g.w > 0 && g.h > 0) {
                std::vector<Uint32> pixels((size_t)g.w * g.h);
                for (int row = 0; row < g.h; ++row)
                    for (int col = 0; col < g.w; ++col)
                        pixels[(size_t)row * g.w + col] =
                            0x00FFFFFFu | ((Uint32)slot->bitmap.buffer[row * slot->bitmap.pitch + col] << 24);
                g.texture = SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, g.w, g.h);
                if (g.texture) {
                    SDL_UpdateTexture(g.texture, nullptr, pixels.data(), g.w * 4);
                    SDL_SetTextureBlendMode(g.texture, SDL_BLENDMODE_BLEND);
                }
            }
        }
        return glyphs_[cp] = g;
    }
    FT_Face face_ = nullptr;
    std::map<uint32_t, Glyph> glyphs_;
    int ascent_ = 0, height_ = 0;
};

bool readable(const std::string& path) {
    FILE* const file = std::fopen(path.c_str(), "rb");
    if (file) std::fclose(file);
    return file != nullptr;
}

#if defined(_WIN32) || defined(__APPLE__)
// The system's own fonts are always in the same place.
std::string find_font(bool bold) {
#ifdef _WIN32
    const char* const windows = getenv("SystemRoot");
    const std::string folder = std::string(windows ? windows : "C:/Windows") + "/Fonts/";
    const std::vector<std::string> names = bold ? std::vector<std::string>{"segoeuib.ttf", "arialbd.ttf"}
                                                : std::vector<std::string>{"segoeui.ttf", "arial.ttf"};
#else
    const std::string folder = "/System/Library/Fonts/";
    const std::vector<std::string> names = bold ? std::vector<std::string>{"Supplemental/Arial Bold.ttf", "Helvetica.ttc"}
                                                : std::vector<std::string>{"Supplemental/Arial.ttf", "Helvetica.ttc"};
#endif
    for (const std::string& name : names)
        if (readable(folder + name)) return folder + name;
    return "";
}
#else
std::string find_font(const char* pattern) {
    std::string path;
    FcPattern* wanted = FcNameParse((const FcChar8*)pattern);
    if (!wanted) return path;
    FcConfigSubstitute(nullptr, wanted, FcMatchPattern);
    FcDefaultSubstitute(wanted);
    FcResult result;
    if (FcPattern* match = FcFontMatch(nullptr, wanted, &result)) {
        FcChar8* file = nullptr;
        if (FcPatternGetString(match, FC_FILE, 0, &file) == FcResultMatch) path = (const char*)file;
        FcPatternDestroy(match);
    }
    FcPatternDestroy(wanted);
    return path;
}
std::string find_font(bool bold) {
    static const FcBool started = FcInit();
    if (!started) return "";
    const std::string path = find_font(bold ? "DejaVu Sans:bold" : "DejaVu Sans");
    return path.empty() ? find_font("sans") : path;
}
#endif

Font g_body, g_small, g_title;

void fill(const SDL_Rect& r, Colour c) {
    SDL_SetRenderDrawColor(g_renderer, c.r, c.g, c.b, 255);
    SDL_RenderFillRect(g_renderer, &r);
}
void text_in(Font& font, const SDL_Rect& r, const std::string& s, Colour c, bool centred = false) {
    const int x = centred ? r.x + (r.w - font.width(s)) / 2 : r.x + 10;
    font.draw(x, r.y + (r.h - font.line_height()) / 2, s, c);
}
// A small arrow head pointing left (direction -1) or right (+1), centred in r.
void arrow(const SDL_Rect& r, int direction, Colour c) {
    const float cx = r.x + r.w / 2.0f, cy = r.y + r.h / 2.0f, s = 6.0f;
    const SDL_Color colour{c.r, c.g, c.b, 255};
    const SDL_Vertex v[3] = {{{cx + direction * s, cy}, colour, {0, 0}},
                             {{cx - direction * s, cy - s}, colour, {0, 0}},
                             {{cx - direction * s, cy + s}, colour, {0, 0}}};
    SDL_RenderGeometry(g_renderer, nullptr, v, 3, nullptr, 0);
}

// ---------------------------------------------------------------------------
// The options.
struct Choice {
    const char* value;
    const char* text;
};
struct Option {
    const char* key;
    const char* label;
    const char* hint;
    std::vector<Choice> choices;
    const char* fallback;
};

const std::vector<Choice> kOnOff = {{"0", "Off"}, {"1", "On"}};

const std::vector<Option>& options() {
    static const std::vector<Option> list = {
        {"preset", "Preset", "Sets all the picture options below at once.",
         {{"custom", "Custom"}, {"original", "Original (Dreamcast)"}, {"default", "Default"}, {"high", "High quality"}}, "default"},
        {"widescreen", "Widescreen 16:9", "Wider field of view. Menus stay 4:3 in the center.", kOnOff, "1"},
        {"hud_edges", "HUD at screen edges", "In widescreen, moves the scoreboard and tactics bars to the corners of the screen.", kOnOff, "0"},
        {"fullscreen", "Fullscreen", "Starts in fullscreen. Press F11 to toggle while playing.", kOnOff, "0"},
        {"scale", "Internal resolution", "Rendering resolution, as a multiple of 640x480.",
         {{"1", "1x (480 lines)"}, {"2", "2x (960 lines)"}, {"3", "3x (1440 lines)"}, {"4", "4x (1920 lines)"}}, "2"},
        {"native_res", "Match window resolution", "Always renders at the window's resolution (sharper, uses more GPU).", kOnOff, "0"},
        {"msaa", "Anti-aliasing (MSAA)", "Smooths polygon edges. 4x roughly doubles GPU use.",
         {{"1", "Off"}, {"2", "2x"}, {"4", "4x"}, {"8", "8x"}}, "4"},
        {"ssaa", "Supersampling", "Renders at a higher resolution and scales down. Cleaner picture, about 4x the GPU use.",
         {{"1", "Off"}, {"2", "2x"}, {"3", "3x"}}, "1"},
        {"aniso", "Anisotropic filtering", "Keeps textures sharp at an angle (pitch, advertising boards).", kOnOff, "1"},
        {"tex_upscale", "Texture upscaling", "Enlarges each texture once, when it loads. 2x uses about 65 MB of video memory.",
         {{"1", "Off"}, {"2", "2x"}, {"3", "3x"}, {"4", "4x"}}, "1"},
        {"alpha_coverage", "Smooth cutout edges", "Smooths the edges of the nets and the crowd (requires MSAA).", kOnOff, "0"},
        {"alpha_mips", "Alpha mipmaps", "Prevents dark halos around distant cutout textures.", kOnOff, "0"},
        {"vsync", "Vertical sync", "Syncs to the display (60 Hz). When off, a timer sets the pace.", kOnOff, "1"},
        {"lang", "Game language", "Language of the in-game text.",
         {{"0", "Japanese"}, {"1", "English"}, {"2", "German"}, {"3", "French"}, {"4", "Spanish"}, {"5", "Italian"}}, "1"},
    };
    return list;
}

bindings::Settings g_settings;
bindings::Map g_map;

std::string option_value(const Option& option) {
    const auto it = g_settings.find(std::string("opt.") + option.key);
    if (it != g_settings.end())
        for (const Choice& choice : option.choices)
            if (it->second == choice.value) return it->second;
    return option.fallback;
}
std::string option_value(const char* key) {
    for (const Option& option : options())
        if (std::string(key) == option.key) return option_value(option);
    return "";
}
int choice_index(const Option& option) {
    const std::string value = option_value(option);
    for (size_t i = 0; i < option.choices.size(); ++i)
        if (value == option.choices[i].value) return (int)i;
    return 0;
}
void set_option(const char* key, const char* value) { g_settings[std::string("opt.") + key] = value; }

void apply_preset(const std::string& preset) {
    struct Values {
        const char *scale, *msaa, *ssaa, *aniso, *upscale, *coverage, *mips;
    };
    Values v{};
    if (preset == "original")
        v = {"1", "1", "1", "0", "1", "0", "0"};
    else if (preset == "default")
        v = {"2", "4", "1", "1", "1", "0", "0"};
    else if (preset == "high")
        v = {"2", "4", "1", "1", "2", "1", "1"};   // no supersampling: about 4x the GPU time
    else
        return;
    set_option("scale", v.scale);
    set_option("msaa", v.msaa);
    set_option("ssaa", v.ssaa);
    set_option("aniso", v.aniso);
    set_option("tex_upscale", v.upscale);
    set_option("alpha_coverage", v.coverage);
    set_option("alpha_mips", v.mips);
    set_option("native_res", "0");
    if (preset == "original") {
        set_option("widescreen", "0");
        set_option("hud_edges", "0");
    }
}

void step_option(int index, int step) {
    const Option& option = options()[index];
    const int count = (int)option.choices.size();
    const int next = ((choice_index(option) + step) % count + count) % count;
    set_option(option.key, option.choices[next].value);
    const std::string key = option.key;
    if (key == "preset")
        apply_preset(option.choices[next].value);
    else if (key != "fullscreen" && key != "vsync" && key != "lang" && key != "widescreen" && key != "hud_edges")
        set_option("preset", "custom");
    bindings::save_settings(g_settings);
}

std::string game_path() {
    const auto it = g_settings.find("game");
    if (it != g_settings.end() && !it->second.empty()) return it->second;
    char* base = SDL_GetBasePath();
    const std::string path = std::string(base ? base : "./") + "vs2" + host::kProgramSuffix;
    SDL_free(base);
    return path;
}

std::vector<std::string> command_line() {
    std::vector<std::string> args = {game_path()};
    auto on = [](const char* key) { return option_value(key) == "1"; };
    args.insert(args.end(), {"--scale", option_value("scale"), "--msaa", option_value("msaa")});
    if (on("fullscreen")) args.push_back("--fullscreen");
    if (!on("vsync")) args.push_back("--no-vsync");
    if (on("widescreen")) {
        args.push_back("--widescreen");
        if (on("hud_edges")) args.push_back("--hud-edges");
    }
    if (!on("aniso")) args.push_back("--no-aniso");
    if (option_value("ssaa") != "1") args.insert(args.end(), {"--ssaa", option_value("ssaa")});
    if (on("alpha_coverage")) args.push_back("--alpha-coverage");
    if (on("alpha_mips")) args.push_back("--alpha-mips");
    if (option_value("tex_upscale") != "1") args.insert(args.end(), {"--tex-upscale", option_value("tex_upscale")});
    if (on("native_res")) args.push_back("--native-res");
    args.insert(args.end(), {"--lang", option_value("lang")});
    args.push_back(g_settings["disc"]);
    return args;
}

// ---------------------------------------------------------------------------
// The controls.
const char* const kControlLabels[bindings::kControlCount] = {"Up",    "Down",   "Left", "Right",   "A button",
                                                              "B button", "X button", "Y button",  "Start",     "C button",
                                                              "Z button", "L trigger", "R trigger",
                                                              "Analog stick up", "Analog stick down",
                                                              "Analog stick left", "Analog stick right"};
const char* const kSlotLabels[bindings::kSlotCount] = {"Primary", "Alternate 1", "Alternate 2"};

// Which joystick a raw binding means: "Joystick 2", or that it is not connected.
std::string joystick_label(const std::string& device) {
    const joysticks::Joystick* j = joysticks::find(device);
    return j ? "Joystick " + std::to_string(j->number) : "Not connected";
}

std::string describe(const bindings::Source& source) {
    switch (source.kind) {
        case bindings::Source::kJoyButton: return joystick_label(source.device) + ": button " + std::to_string(source.code + 1);
        case bindings::Source::kJoyAxis:
            return joystick_label(source.device) + ": axis " + std::to_string(source.code + 1) + (source.direction < 0 ? " −" : " +");
        case bindings::Source::kJoyHat:
            return joystick_label(source.device) + ": D-pad " + (source.code ? std::to_string(source.code + 1) + " " : "") +
                   (source.direction == SDL_HAT_UP     ? "up"
                    : source.direction == SDL_HAT_DOWN ? "down"
                    : source.direction == SDL_HAT_LEFT ? "left"
                                                       : "right");
        case bindings::Source::kKey: return SDL_GetKeyName((SDL_Keycode)source.code);
        case bindings::Source::kMouseButton:
            switch (source.code) {
                case SDL_BUTTON_LEFT: return "Left mouse button";
                case SDL_BUTTON_MIDDLE: return "Middle mouse button";
                case SDL_BUTTON_RIGHT: return "Right mouse button";
            }
            return "Mouse button " + std::to_string(source.code);
        case bindings::Source::kPadButton:
            switch (source.code) {
                case SDL_CONTROLLER_BUTTON_A: return "A";
                case SDL_CONTROLLER_BUTTON_B: return "B";
                case SDL_CONTROLLER_BUTTON_X: return "X";
                case SDL_CONTROLLER_BUTTON_Y: return "Y";
                case SDL_CONTROLLER_BUTTON_BACK: return "Back / Select";
                case SDL_CONTROLLER_BUTTON_GUIDE: return "Guide";
                case SDL_CONTROLLER_BUTTON_START: return "Start";
                case SDL_CONTROLLER_BUTTON_LEFTSTICK: return "Left stick click";
                case SDL_CONTROLLER_BUTTON_RIGHTSTICK: return "Right stick click";
                case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return "LB / L1";
                case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return "RB / R1";
                case SDL_CONTROLLER_BUTTON_DPAD_UP: return "D-pad up";
                case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return "D-pad down";
                case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return "D-pad left";
                case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return "D-pad right";
            }
            return "Button " + std::to_string(source.code);
        case bindings::Source::kPadAxis: {
            const bool negative = source.direction < 0;
            switch (source.code) {
                case SDL_CONTROLLER_AXIS_LEFTX: return negative ? "Left stick left" : "Left stick right";
                case SDL_CONTROLLER_AXIS_LEFTY: return negative ? "Left stick up" : "Left stick down";
                case SDL_CONTROLLER_AXIS_RIGHTX: return negative ? "Right stick left" : "Right stick right";
                case SDL_CONTROLLER_AXIS_RIGHTY: return negative ? "Right stick up" : "Right stick down";
                case SDL_CONTROLLER_AXIS_TRIGGERLEFT: return "Left trigger (LT / L2)";
                case SDL_CONTROLLER_AXIS_TRIGGERRIGHT: return "Right trigger (RT / R2)";
            }
            return "Axis " + std::to_string(source.code);
        }
        case bindings::Source::kNone: break;
    }
    return "—";
}

int g_player = 0;   // whose controls the tab shows

void save_bindings() {
    bindings::to_settings(g_map, g_settings);
    bindings::save_settings(g_settings);
}

void bind(int control, int slot, const bindings::Source& source) {
    bindings::PlayerMap& player = g_map.player[g_player];
    if (source.kind != bindings::Source::kNone)   // an input drives one control of the player
        for (auto& slots : player.source)
            for (bindings::Source& other : slots)
                if (other == source) other = {};
    player.source[control][slot] = source;
    save_bindings();
}

// ---------------------------------------------------------------------------
// The window's state.
enum Tab { kOptionsTab, kControlsTab };
enum Action { kNoAction, kSelectTab, kChooseDisc, kOptionRow, kOptionPrevious, kOptionNext, kPlay, kQuit, kCell, kSelectPlayer, kDefaults };
struct Region {
    SDL_Rect rect;
    Action action;
    int argument;
};

int g_tab = kOptionsTab;
int g_row = 0;                    // options tab: 0 the disc, 1.. the options
int g_cellControl = 0, g_cellSlot = 0;
bool g_capturing = false;         // waiting for the input to bind to the selected cell
bool g_editingDisc = false;       // typing the disc path
std::string g_message;            // the line above the buttons
bool g_messageIsError = false;
std::vector<Region> g_regions;
std::vector<std::vector<int>> g_axisRest;   // while capturing: every joystick's axes as they were at the start
bool g_running = true;

void say(const std::string& message, bool error = false) {
    g_message = message;
    g_messageIsError = error;
}

void region(const SDL_Rect& rect, Action action, int argument = 0) { g_regions.push_back({rect, action, argument}); }

void draw_button(const SDL_Rect& r, const std::string& label, Colour colour, Action action, int argument = 0) {
    fill(r, colour);
    text_in(g_body, r, label, kText, true);
    region(r, action, argument);
}

void draw_options() {
    const int left = 40, width = kWidth - 80, rowHeight = 32, valueX = 470;
    // the disc
    SDL_Rect row{left, 122, width, rowHeight};
    fill(row, g_row == 0 ? kSelected : kRowColour);
    text_in(g_body, row, "Game disc (.cdi)", kText);
    const std::string disc = g_settings["disc"];
    SDL_Rect value{valueX, row.y, width - (valueX - left), rowHeight};
    if (g_editingDisc) {
        fill({value.x, value.y + 3, value.w - 6, value.h - 6}, kBackground);
        text_in(g_small, value, disc + "|", kAccent);
    } else {
        std::string shown = disc.empty() ? "click to browse, or drop the file here" : disc;
        while (g_small.width(shown) > value.w - 20 && shown.size() > 8) shown = "…" + shown.substr(shown.size() * 3 / 4 > 4 ? 5 : 1);
        text_in(g_small, value, shown, disc.empty() ? kAccent : kDim);
    }
    region(row, kChooseDisc);
    // the options
    const std::vector<Option>& list = options();
    for (size_t i = 0; i < list.size(); ++i) {
        row = {left, 164 + (int)i * rowHeight, width, rowHeight - 2};
        const bool selected = g_row == (int)i + 1;
        fill(row, selected ? kSelected : kRowColour);
        text_in(g_body, row, list[i].label, kText);
        const SDL_Rect previous{valueX, row.y, 30, row.h}, next{left + width - 34, row.y, 30, row.h};
        const SDL_Rect middle{previous.x + previous.w, row.y, next.x - previous.x - previous.w, row.h};
        arrow(previous, -1, selected ? kAccent : kDim);
        arrow(next, 1, selected ? kAccent : kDim);
        text_in(g_body, middle, list[i].choices[choice_index(list[i])].text, selected ? kAccent : kText, true);
        region(row, kOptionRow, (int)i);
        region(previous, kOptionPrevious, (int)i);
        region({middle.x, middle.y, middle.w + next.w, middle.h}, kOptionNext, (int)i);
    }
    const char* hint = g_row == 0 ? "An image of your Virtua Striker 2 disc (Dreamcast). Press Enter to browse for it."
                                  : list[g_row - 1].hint;
    g_small.draw(left + 10, 164 + (int)list.size() * rowHeight + 8, hint, kDim);
}

void start_capture() {
    g_capturing = true;
    g_axisRest.clear();
    for (const joysticks::Joystick& j : joysticks::connected()) {
        std::vector<int>& axes = g_axisRest.emplace_back();
        for (int axis = 0; axis < SDL_JoystickNumAxes(j.joystick); ++axis) axes.push_back(SDL_JoystickGetAxis(j.joystick, axis));
    }
}

void draw_controls() {
    const int left = 40, rowHeight = 25, labelWidth = 190, cellWidth = 226, top = 176;
    const joysticks::Joystick* own = joysticks::of_player(g_map, g_player);
    for (int player = 0; player < bindings::kPlayerCount; ++player) {
        const SDL_Rect r{left + player * 134, 118, 130, 30};
        fill(r, g_player == player ? kSelected : kPanel);
        text_in(g_body, r, "Player " + std::to_string(player + 1), g_player == player ? kText : kDim, true);
        region(r, kSelectPlayer, player);
    }
    g_small.draw(left + bindings::kPlayerCount * 134 + 12, 125,
                 own ? "Joystick " + std::to_string(own->number) + ": " + own->name : "No joystick for this player",
                 own ? kText : kDim);
    g_small.draw(left + 10, top - 22, "Dreamcast control", kDim);
    for (int slot = 0; slot < bindings::kSlotCount; ++slot)
        g_small.draw(left + labelWidth + slot * (cellWidth + 4) + 10, top - 22, kSlotLabels[slot], kDim);
    for (int control = 0; control < bindings::kControlCount; ++control) {
        const int y = top + control * rowHeight;
        fill({left, y, labelWidth - 4, rowHeight - 2}, kRowColour);
        text_in(g_small, {left, y, labelWidth - 4, rowHeight - 2}, kControlLabels[control], kText);
        for (int slot = 0; slot < bindings::kSlotCount; ++slot) {
            const SDL_Rect cell{left + labelWidth + slot * (cellWidth + 4), y, cellWidth, rowHeight - 2};
            const bool selected = control == g_cellControl && slot == g_cellSlot;
            fill(cell, selected ? kSelected : kRowColour);
            const bindings::Source& source = g_map.player[g_player].source[control][slot];
            if (selected && g_capturing)
                text_in(g_small, cell, "press any button…", kAccent);
            else
                text_in(g_small, cell, describe(source), source.kind == bindings::Source::kNone ? kDim : kText);
            region(cell, kCell, control * bindings::kSlotCount + slot);
        }
    }
    const int below = top + bindings::kControlCount * rowHeight + 4;
    g_small.draw(left + 10, below, "Click a cell, then press a key or mouse button, or any button, D-pad direction or axis on a joystick.", kDim);
    g_small.draw(left + 10, below + 18, "Delete or right-click: clear   ·   Esc: cancel", kDim);
    draw_button({360, kHeight - 60, 220, 44}, "Restore defaults", kPanel, kDefaults);
}

void draw() {
    g_regions.clear();
    SDL_SetRenderDrawColor(g_renderer, kBackground.r, kBackground.g, kBackground.b, 255);
    SDL_RenderClear(g_renderer);
    g_title.draw(40, 20, "Virtua Striker 2", kText);
    g_small.draw(40 + g_title.width("Virtua Striker 2") + 16, 36, "native port", kDim);
    const char* const tabs[2] = {"Options", "Controls"};
    for (int tab = 0; tab < 2; ++tab) {
        const SDL_Rect r{40 + tab * 164, 72, 160, 36};
        fill(r, g_tab == tab ? kSelected : kPanel);
        text_in(g_body, r, tabs[tab], g_tab == tab ? kText : kDim, true);
        region(r, kSelectTab, tab);
    }
    g_small.draw(40 + 2 * 164 + 12, 82, "Press Tab to switch tabs", kDim);
    if (g_tab == kOptionsTab)
        draw_options();
    else
        draw_controls();
    if (!g_message.empty()) g_small.draw(50, kHeight - 86, g_message, g_messageIsError ? kError : kAccent);
    draw_button({40, kHeight - 60, 300, 44}, "Play  (F5)", kGo, kPlay);
    draw_button({kWidth - 40 - 160, kHeight - 60, 160, 44}, "Quit", kPanel, kQuit);
    SDL_RenderPresent(g_renderer);
}

// ---------------------------------------------------------------------------
// Actions.
// A desktop file chooser if the system has one; false when none could be run (the caller then lets the user type).
#ifdef _WIN32
bool file_dialog(std::string& path) {
    char name[4096] = "";
    OPENFILENAMEA dialog{};
    dialog.lStructSize = sizeof dialog;
    dialog.lpstrFilter = "Disc image (*.cdi)\0*.cdi\0";
    dialog.lpstrFile = name;
    dialog.nMaxFile = sizeof name;
    dialog.lpstrTitle = "Virtua Striker 2 disc";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (GetOpenFileNameA(&dialog)) path = name;
    return true;
}
#else
bool file_dialog(std::string& path) {
    for (const char* command : {
#ifdef __APPLE__
             "osascript -e 'POSIX path of (choose file with prompt \"Virtua Striker 2 disc (.cdi)\")' 2>/dev/null"
#else
             "zenity --file-selection --title='Virtua Striker 2 disc' --file-filter='Disc image | *.cdi *.CDI' 2>/dev/null",
             "kdialog --getopenfilename . '*.cdi' 2>/dev/null"
#endif
         }) {
        FILE* pipe = popen(command, "r");
        if (!pipe) continue;
        char line[4096] = "";
        const bool got = std::fgets(line, sizeof line, pipe) != nullptr;
        const int status = pclose(pipe);
        if (WIFEXITED(status) && WEXITSTATUS(status) == 127) continue;   // not installed: try the next
        if (got) {
            path = line;
            while (!path.empty() && (path.back() == '\n' || path.back() == '\r')) path.pop_back();
        }
        return true;   // a dialog ran (the user may have cancelled it)
    }
    return false;
}
#endif

void choose_disc() {
    std::string path;
    if (file_dialog(path)) {
        if (!path.empty()) {
            g_settings["disc"] = path;
            bindings::save_settings(g_settings);
            say("");
        }
    } else {
        g_editingDisc = true;
        SDL_StartTextInput();
        say("Type or paste (Ctrl+V) the path to the .cdi file, then press Enter.");
    }
}

void play() {
    bindings::save_settings(g_settings);
    const std::string disc = g_settings["disc"];
    if (disc.empty() || !readable(disc)) {
        say(disc.empty() ? "Choose the game disc (.cdi) first." : "Could not read the disc: " + disc, true);
        g_tab = kOptionsTab;
        g_row = 0;
        return;
    }
    const std::vector<std::string> args = command_line();
    if (!readable(args[0])) {
        say("Could not find the game executable: " + args[0], true);
        return;
    }
    joysticks::close_all();   // the game opens them itself
    SDL_HideWindow(g_window);
    const int status = host::run_program(args);
    SDL_ShowWindow(g_window);
    SDL_RaiseWindow(g_window);
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    joysticks::open_all();
    if (status == 3)
        say("This is not a disc image of Virtua Striker 2 (USA) that the game can read.", true);
    else if (status != 0)
        say("The game exited with an error. Run the launcher from a terminal to see the message.", true);
    else
        say("");
}

void act(const Region& hit, int button) {
    switch (hit.action) {
        case kSelectTab: g_tab = hit.argument; break;
        case kChooseDisc:
            g_row = 0;
            choose_disc();
            break;
        case kOptionRow: g_row = hit.argument + 1; break;
        case kOptionPrevious:
            g_row = hit.argument + 1;
            step_option(hit.argument, -1);
            break;
        case kOptionNext:
            g_row = hit.argument + 1;
            step_option(hit.argument, button == SDL_BUTTON_RIGHT ? -1 : 1);
            break;
        case kPlay: play(); break;
        case kQuit: g_running = false; break;
        case kCell:
            g_cellControl = hit.argument / bindings::kSlotCount;
            g_cellSlot = hit.argument % bindings::kSlotCount;
            if (button == SDL_BUTTON_RIGHT)
                bind(g_cellControl, g_cellSlot, {});
            else
                start_capture();
            break;
        case kSelectPlayer: g_player = hit.argument; break;
        case kDefaults:
            g_map.player[g_player] = bindings::defaults(g_player);
            save_bindings();
            say("Controls for player " + std::to_string(g_player + 1) + " restored to the defaults.");
            break;
        case kNoAction: break;
    }
}

void click(int x, int y, int button) {
    const SDL_Point point{x, y};
    // the last region drawn over a point wins (the arrows sit on top of their row)
    for (auto it = g_regions.rbegin(); it != g_regions.rend(); ++it)
        if (SDL_PointInRect(&point, &it->rect)) {
            act(*it, button);
            return;
        }
}

// The input an event stands for, whatever the device; kNone when it is not one (a release, a small axis movement).
bindings::Source pressed_input(const SDL_Event& event) {
    using bindings::Source;
    switch (event.type) {
        case SDL_KEYDOWN: return event.key.repeat ? Source{} : Source{Source::kKey, (int)event.key.keysym.sym};
        case SDL_MOUSEBUTTONDOWN: return {Source::kMouseButton, (int)event.button.button};
        case SDL_JOYBUTTONDOWN:
            if (const joysticks::Joystick* j = joysticks::find(event.jbutton.which))
                return {Source::kJoyButton, (int)event.jbutton.button, 1, false, j->device};
            break;
        case SDL_JOYHATMOTION:
            if (const joysticks::Joystick* j = joysticks::find(event.jhat.which))
                for (int direction : {SDL_HAT_UP, SDL_HAT_DOWN, SDL_HAT_LEFT, SDL_HAT_RIGHT})
                    if (event.jhat.value == direction) return {Source::kJoyHat, (int)event.jhat.hat, direction, false, j->device};
            break;
        case SDL_JOYAXISMOTION:
            if (const joysticks::Joystick* j = joysticks::find(event.jaxis.which)) {
                const size_t index = (size_t)(j - joysticks::connected().data());
                if (index >= g_axisRest.size() || event.jaxis.axis >= g_axisRest[index].size()) break;
                const int rest = g_axisRest[index][event.jaxis.axis], moved = event.jaxis.value - rest;
                if (std::abs(moved) < 20000) break;
                // an axis that rests at an end is a trigger: its whole travel counts
                return {Source::kJoyAxis, (int)event.jaxis.axis, moved < 0 ? -1 : 1, std::abs(rest) > 24000, j->device};
            }
            break;
    }
    return {};
}

// While a cell waits for its input: true when the event was used.
bool capture(const SDL_Event& event) {
    if (event.type == SDL_KEYDOWN && event.key.keysym.sym == SDLK_ESCAPE) {
        g_capturing = false;
        return true;
    }
    const bindings::Source source = pressed_input(event);
    if (source.kind == bindings::Source::kNone) return event.type == SDL_KEYDOWN;
    bind(g_cellControl, g_cellSlot, source);
    g_capturing = false;
    return true;
}

// While the disc path is typed: true when the event was used.
bool edit_disc(const SDL_Event& event) {
    std::string& disc = g_settings["disc"];
    if (event.type == SDL_TEXTINPUT) {
        disc += event.text.text;
        return true;
    }
    if (event.type != SDL_KEYDOWN) return false;
    const SDL_Keycode key = event.key.keysym.sym;
    if (key == SDLK_BACKSPACE) {
        while (!disc.empty() && ((unsigned char)disc.back() & 0xC0) == 0x80) disc.pop_back();
        if (!disc.empty()) disc.pop_back();
    } else if (key == SDLK_v && (event.key.keysym.mod & KMOD_CTRL)) {
        if (char* clip = SDL_GetClipboardText()) {
            disc += clip;
            SDL_free(clip);
        }
    } else if (key == SDLK_RETURN || key == SDLK_KP_ENTER || key == SDLK_ESCAPE) {
        g_editingDisc = false;
        SDL_StopTextInput();
        bindings::save_settings(g_settings);
        say("");
    }
    return true;
}

void key_down(const SDL_KeyboardEvent& key) {
    const SDL_Keycode k = key.keysym.sym;
    if (k == SDLK_ESCAPE) {
        g_running = false;
    } else if (k == SDLK_F5) {
        play();
    } else if (k == SDLK_TAB) {
        g_tab = g_tab == kOptionsTab ? kControlsTab : kOptionsTab;
    } else if (g_tab == kOptionsTab) {
        const int rows = (int)options().size() + 1;
        if (k == SDLK_UP) g_row = (g_row + rows - 1) % rows;
        if (k == SDLK_DOWN) g_row = (g_row + 1) % rows;
        if (g_row > 0 && (k == SDLK_LEFT || k == SDLK_RIGHT)) step_option(g_row - 1, k == SDLK_LEFT ? -1 : 1);
        if (k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_SPACE) {
            if (g_row == 0)
                choose_disc();
            else
                step_option(g_row - 1, 1);
        }
    } else {
        if (k == SDLK_UP) g_cellControl = (g_cellControl + bindings::kControlCount - 1) % bindings::kControlCount;
        if (k == SDLK_DOWN) g_cellControl = (g_cellControl + 1) % bindings::kControlCount;
        if (k == SDLK_LEFT) g_cellSlot = (g_cellSlot + bindings::kSlotCount - 1) % bindings::kSlotCount;
        if (k == SDLK_RIGHT) g_cellSlot = (g_cellSlot + 1) % bindings::kSlotCount;
        if (k == SDLK_RETURN || k == SDLK_KP_ENTER) start_capture();
        if (k == SDLK_1 || k == SDLK_2) g_player = k - SDLK_1;
        if (k == SDLK_DELETE || k == SDLK_BACKSPACE) bind(g_cellControl, g_cellSlot, {});
    }
}

void handle(const SDL_Event& event) {
    if (event.type == SDL_QUIT) {
        g_running = false;
    } else if (joysticks::handle_event(event)) {
        g_capturing = false;   // the axes' rest positions no longer match the list
    } else if (event.type == SDL_DROPFILE) {
        g_settings["disc"] = event.drop.file;
        SDL_free(event.drop.file);
        bindings::save_settings(g_settings);
        say("");
    } else if (g_capturing && capture(event)) {
    } else if (g_editingDisc && edit_disc(event)) {
    } else if (event.type == SDL_KEYDOWN) {
        key_down(event.key);
    } else if (event.type == SDL_MOUSEBUTTONDOWN) {
        click(event.button.x, event.button.y, event.button.button);
    } else if (event.type == SDL_MOUSEWHEEL && g_tab == kOptionsTab && g_row > 0 && event.wheel.y != 0) {
        step_option(g_row - 1, event.wheel.y > 0 ? -1 : 1);
    }
}

}  // namespace

int main(int argc, char** argv) {
    g_settings = bindings::load_settings();
    g_map = bindings::from_settings(g_settings);
    bool printCommand = false;   // --print-command: show the game's command line for the saved options and leave
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--print-command")
            printCommand = true;
        else
            g_settings["disc"] = argv[i];   // vs2-launcher <disc.cdi>
    }
    // Files saved while "high" still included supersampling.
    if (option_value("preset") == "high") set_option("ssaa", "1");
    if (printCommand) {
        for (const std::string& argument : command_line()) std::printf("'%s' ", argument.c_str());
        std::printf("\n");
        return 0;
    }
    // VS2_LAUNCHER_SHOT=<file.bmp> draws one frame into the file and leaves (VS2_LAUNCHER_TAB=1: the controls tab,
    // VS2_LAUNCHER_PLAYER=2: of player 2).
    const char* shot = getenv("VS2_LAUNCHER_SHOT");
    // SDL would hold the mouse from a button's press to its release. The disc chooser opens on the press and the launcher
    // waits for it, so the chooser would never get a click.
    SDL_SetHint("SDL_MOUSE_AUTO_CAPTURE", "0");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return 1;
    }
    g_window = SDL_CreateWindow("Virtua Striker 2 - Launcher", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, kWidth, kHeight,
                                SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    g_renderer = g_window ? SDL_CreateRenderer(g_window, -1, shot ? SDL_RENDERER_SOFTWARE : SDL_RENDERER_PRESENTVSYNC) : nullptr;
    if (!g_renderer && g_window) g_renderer = SDL_CreateRenderer(g_window, -1, SDL_RENDERER_SOFTWARE);
    if (!g_renderer) {
        std::fprintf(stderr, "window: %s\n", SDL_GetError());
        return 1;
    }
    SDL_RenderSetLogicalSize(g_renderer, kWidth, kHeight);   // mouse positions arrive in these units too
    SDL_EventState(SDL_DROPFILE, SDL_ENABLE);
    SDL_StopTextInput();
    const std::string regular = find_font(false);
    std::string bold = find_font(true);
    if (bold.empty()) bold = regular;
    if (FT_Init_FreeType(&g_freetype) != 0 || !g_body.open(regular, 17) || !g_small.open(regular, 14) || !g_title.open(bold, 30)) {
        std::fprintf(stderr, "launcher: no usable font (%s)\n", regular.c_str());
        return 1;
    }
    if (shot) {
        if (const char* tab = getenv("VS2_LAUNCHER_TAB")) g_tab = atoi(tab) ? kControlsTab : kOptionsTab;
        if (const char* player = getenv("VS2_LAUNCHER_PLAYER")) g_player = std::clamp(atoi(player), 1, bindings::kPlayerCount) - 1;
        joysticks::open_all();
        draw();
        SDL_Surface* surface = SDL_CreateRGBSurfaceWithFormat(0, kWidth, kHeight, 32, SDL_PIXELFORMAT_ARGB8888);
        SDL_RenderReadPixels(g_renderer, nullptr, SDL_PIXELFORMAT_ARGB8888, surface->pixels, surface->pitch);
        const int failed = SDL_SaveBMP(surface, shot);
        SDL_Quit();
        return failed ? 1 : 0;
    }
    draw();
    while (g_running) {
        SDL_Event event;
        if (!SDL_WaitEventTimeout(&event, 500)) continue;
        do handle(event);
        while (g_running && SDL_PollEvent(&event));
        draw();
    }
    bindings::save_settings(g_settings);
    SDL_Quit();
    return 0;
}
