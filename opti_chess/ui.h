#pragma once

// Widgets of the GUI panel (immediate mode, raylib). Implementation in ui.cpp.
//  - ui:: tokens: the only place with colours and sizes of the panel.
//  - Ui: every coordinate is given on a page, scaled to the window and centred (UiPage).
//  - UiLayout: size of the page and places of the main parts for the shape of the window. Around
//    16:9 the page is always 1280x720 (UI_PAGE_W x UI_PAGE_H).
//  - A widget draws itself and returns true on the frame where it is clicked (press and
//    release inside it). It never runs the action: see UiAction.
//  - UiAction: what a click asks for. draw() stores it, the loop of main_gui.h runs it in the
//    branch of the matching key, so the mouse and the keyboard share one code path.
// See also: gui_panel.cpp (the screens), ui_text.h (strings), scripts/make_ui_icons.py (icons).

#include <string>
#include "raylib.h"
#include "ui_text.h"

namespace ui {
	// Colours (dark theme only)
	inline constexpr Color BG = { 25, 25, 25, 255 };
	inline constexpr Color TILE = { 0, 0, 0, 255 };
	inline constexpr Color TILE_RAISED = { 40, 28, 28, 255 };
	inline constexpr Color LINE = { 85, 40, 40, 255 };
	inline constexpr Color LINE_STRONG = { 130, 60, 60, 255 };
	inline constexpr Color TEXT = { 255, 75, 75, 255 };
	inline constexpr Color DIM = { 150, 150, 200, 255 };
	inline constexpr Color ACCENT = { 255, 75, 75, 255 };
	inline constexpr Color ACCENT_TEXT = { 255, 226, 76, 255 };
	inline constexpr Color ON_ACCENT = { 0, 0, 0, 255 };
	inline constexpr Color KNOB = { 255, 255, 255, 255 };
	// Chances: White, draw, Black
	inline constexpr Color CHANCE_WHITE = { 224, 206, 186, 255 };
	inline constexpr Color CHANCE_DRAW = { 141, 128, 117, 255 };
	inline constexpr Color CHANCE_BLACK = { 57, 50, 47, 255 };
	// Bar of an evaluation theme that favours Black (White: CHANCE_WHITE)
	inline constexpr Color THEME_BLACK = { 140, 90, 64, 255 };

	// Test passed, value expected
	inline constexpr Color GOOD = { 120, 200, 120, 255 };

	// Radii
	inline constexpr float R_TILE = 12.0f;
	inline constexpr float R_BUTTON = 10.0f;

	// WCAG contrast ratio of two opaque colours (1 to 21)
	double contrast(Color a, Color b);
}

inline constexpr float UI_PAGE_W = 1280.0f;
inline constexpr float UI_PAGE_H = 720.0f;

// Same order as ICONS in scripts/make_ui_icons.py
enum class Icon {
	play, stop, prev, next, first, last, flip, add, best, trash, arrow, clock, paste, copy, gear, user, bot, puzzle,
	camera, globe, board, chart, save, full, branch, bolt, link,
	flask, check, cross, list, lens, count
};

// In the order of F1 to F5
enum class UiTab { play, analysis, position, settings, tests, count };

enum class UiAction {
	none,
	toggle_clock, reset_clock, minutes, toggle_zero, // minutes: arg 1 to 9; toggle_zero: arg 1 White, 0 Black
	analyze, stop, play_best, clear, promote, arrows,
	new_game, puzzle, paste_fen, copy_fen, copy_pgn, save, load, screenshot, chesscom,
	graph, main_table, forced, boost, follow_board, auto_play, full_screen, // forced: arg = period
	first, prev, next, last, flip,
	// Tests tab, run by GUI::run_tests_action. arg: index in the list, iterations, or ply of the game
	tests_open, tests_check, tests_check_all, tests_stop, tests_iterations, tests_add, tests_remove, tests_copy,
	puzzles_start, puzzle_open, review_paste, review_board, review_open, match_start, match_open
};

// Scale and offset of the page in a window
struct UiPage {
	float scale = 1.0f, x = 0.0f, y = 0.0f;
	static UiPage fit(int window_w, int window_h, float page_w = UI_PAGE_W, float page_h = UI_PAGE_H);
	Rectangle map(const Rectangle& r) const { return { x + r.x * scale, y + r.y * scale, r.width * scale, r.height * scale }; }
};

// Main parts of the page, in page units
struct UiLayout {
	// normal: board and column side by side. below: square and tall windows, the report goes under
	// the board. wide: the column takes all the width.
	enum class Kind { normal, below, wide };

	Kind kind = Kind::normal;
	float page_w = UI_PAGE_W, page_h = UI_PAGE_H;
	Rectangle board = { 40.0f, 64.0f, 568.0f, 568.0f };
	Rectangle bar = { 4.0f, 64.0f, 32.0f, 568.0f }; // chances beside the board
	float row_top = 28.0f, row_bottom = 658.0f;     // middle of the player rows
	float column_x = 640.0f, column_w = 624.0f;     // tabs, buttons and navigation
	bool narrow = false;                            // column too thin for one row of tabs
	float tile_y = 76.0f, tile_bottom = 556.0f;     // content of the tab
	float primary_y = 572.0f, nav_y = 648.0f, bottom_y = 703.0f;
	Rectangle report = { 0.0f, 0.0f, 0.0f, 0.0f };  // below: tile under the board

	static UiLayout for_window(int window_w, int window_h);
	float column_right() const { return column_x + column_w; }
};

class Ui {
public:
	enum class Size { small, body, big };       // 12, 15 and 26 px on the page
	enum class Style { normal, primary, ghost, on };
	enum class Align { left, center, right };

	UiPage page;

	// Loads the icons and the fonts; to call again when the window size changes
	void load(int window_w, int window_h, const UiLayout& layout);
	// Reads the mouse for this frame
	void begin_frame(bool enabled = true);

	bool hovered(const Rectangle& r) const;
	bool clicked(const Rectangle& r) const;

	void box(const Rectangle& r, float radius, Color fill, Color border);
	void line(Vector2 from, Vector2 to, float width, Color c);
	void ring(float x, float y_mid, float radius, Color c);
	float text_width(const std::string& s, Size size, bool bold = false) const;
	std::string ellipsis(const std::string& s, float max_width, Size size, bool bold = false) const;
	// y_mid: middle of the line
	void text(const std::string& s, float x, float y_mid, Size size, Color c, bool bold = false, Align align = Align::left);
	void icon(Icon i, float x, float y_mid, float size, Color c);
	// Key hint; returns its width
	float key_width(const std::string& key) const;
	void key(const std::string& key, float x, float y_mid, bool on_accent = false);
	void key_right(const std::string& key, float right, float y_mid);

	float button_width(const std::string& label, const std::string& key) const;
	bool button(const Rectangle& r, Icon i, const std::string& label, const std::string& key, Style style = Style::normal, float icon_size = 20.0f);
	bool toggle_row(float x, float right, float y_mid, Icon i, const std::string& label, const std::string& key, bool on);
	// One part of a segmented control: parts are drawn left to right in a box
	bool segment(const Rectangle& r, const std::string& label, bool on, bool is_first, bool is_last, const Icon* i = nullptr);
	// White / draw / Black bar, along the longer side; white_last: White at the right or bottom end
	void chances(const Rectangle& r, float white, float draw, bool white_last = false);

private:
	Font _fonts[2][3] = {}; // [bold][size]
	Texture2D _icons = {};
	Vector2 _mouse = {}, _down_at = { -1.0f, -1.0f };
	bool _down = false, _released = false, _enabled = true;
	bool pressed(const Rectangle& r) const;
	float font_px(Size size) const;
};
