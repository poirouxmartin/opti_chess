// The part of the GUI around the board: player rows, chances bar and the five tabs on the right
// (Play, Analysis, Position, Tests in gui_tests_tab.cpp, Settings). Positions are on the page of ui.h; UiLayout places the main
// parts for the shape of the window, each tab draws itself in the tile it receives.
//  - A click only stores a UiAction; the loop of main_gui.h runs it like the matching key.
//  - The analysis screen reads the TreeSnapshot, never the search tree.
// See also: gui.h, gui.cpp (board, worker, snapshot), ui.h (widgets), ui_text.h (strings).
#include "gui.h"
#include <algorithm>
#include <iomanip>
#include <sstream>

bool get_boost_mode(); // gui.cpp

namespace {
	constexpr float PAD = 16.0f; // inside a tile
	constexpr float TAB_W = 624.0f; // widest content of the tabs, Analysis aside
	constexpr float PRIMARY_H = 56.0f, BUTTON_H = 40.0f, GAP = 8.0f;
	constexpr float WIDE_FIGURES = 860.0f; // tile where the chances fit beside the figures
	constexpr Color NO_BORDER = { 0, 0, 0, 0 };
	constexpr Txt THEMES[8] = { Txt::material, Txt::placement, Txt::activity, Txt::tactics, Txt::pawns, Txt::king, Txt::endgame, Txt::nature };
	constexpr clock_t MESSAGE_TIME = 3 * CLOCKS_PER_SEC;
	const string NO_VALUE = "\xE2\x80\x93";
	using S = Ui::Size;
	using St = Ui::Style;
	using Al = Ui::Align;

	// "Ra8#", without the result move_label adds to it ("Ra8# 1-0")
	string short_label(const string& label) { return label.substr(0, label.find(' ')); }
	string percent(const float x) { return to_string((int)std::lround(100.0f * x)) + "%"; }
	string signed_label(const int v) { return (v > 0 ? "+" : "") + to_string(v); }
}

vector<EvalTheme> eval_themes(const string& components) {
	static const char* const TITLES[8] = { "MATERIAL", "POSITIONING", "ACTIVITY", "TACTICS", "PAWN STRUCTURE", "KING", "ENDGAME", "POSITION NATURE" };
	static const string TOTAL = "--- TOTAL: ";
	vector<EvalTheme> themes;
	for (const char* title : TITLES) {
		const string head = "\n" + string(title) + "\n";
		const size_t from = components.find(head);
		const size_t end = from == string::npos ? from : components.find(TOTAL, from);
		if (end == string::npos) return {};
		const size_t body = from + head.size();
		themes.push_back({ atoi(components.c_str() + end + TOTAL.size()), components.substr(body, end - body) });
	}
	return themes;
}

string eval_label(const int value, const int mate, const int decimals) {
	if (mate != 0) return (value > 0 ? "+M" : "-M") + to_string(abs(mate));
	const double unit = pow(10.0, decimals);
	const double shown = std::round(value / 100.0 * unit) / unit;
	stringstream s;
	if (shown != 0.0) s << showpos;
	s << fixed << setprecision(decimals) << (shown != 0.0 ? shown : 0.0); // never "-0.0"
	return s.str();
}

vector<AnalysisLine> analysis_lines(const Node& root, const Move& best, const Move& best_eval, const size_t max_lines, const int plies) {
	vector<AnalysisLine> lines;
	if (root._board == nullptr) return lines;
	const int color = root._board->get_color();
	vector<pair<Move, const ChildLink*>> moves;
	for (auto const& [move, link] : root._children)
		if (link._node != nullptr && link._node->_board != nullptr) moves.push_back({ move, &link });
	// The most explored moves, the two chosen ones and the mates always among them, then by value for the side to move
	const auto chosen = [&](const Move& m) { return m == best || m == best_eval; };
	std::sort(moves.begin(), moves.end(), [&](auto const& a, auto const& b) {
		if (chosen(a.first) != chosen(b.first)) return chosen(a.first);
		const bool mate_a = root.mates_now(*a.second), mate_b = root.mates_now(*b.second);
		if (mate_a != mate_b) return mate_a;
		return (int)a.second->_chosen_iterations > (int)b.second->_chosen_iterations;
	});
	if (moves.size() > max_lines) moves.resize(max_lines);
	std::stable_sort(moves.begin(), moves.end(), [color](auto const& a, auto const& b) {
		return a.second->_node->_deep_evaluation._value * color > b.second->_node->_deep_evaluation._value * color;
	});

	const int iterations = max(1, (int)root._iterations);
	for (auto const& [move, link] : moves) {
		AnalysisLine line;
		line.label = short_label(root._board->move_label(move));
		const Evaluation e = link->_node->_deep_evaluation.shown();
		line.value = e._value;
		line.mate = root._board->is_eval_mate(e._value);
		line.wdl = e._wdl;
		line.share = min(1.0f, (float)(int)link->_chosen_iterations / iterations);
		line.best = move == best;
		const Node* node = link->_node;
		for (int ply = 0; ply < plies && !node->_is_terminal; ply++) {
			const Move next = node->get_display_continuation_move();
			if (next.is_null_move()) break;
			const auto it = node->_children.find(next);
			if (it == node->_children.end() || it->second._node == nullptr || it->second._node->_board == nullptr) break;
			line.line += (line.line.empty() ? "" : " ") + short_label(node->_board->move_label(next));
			node = it->second._node;
		}
		lines.push_back(line);
	}
	return lines;
}

// Asks the loop to run an action (main_gui.h)
void GUI::ask(const UiAction action, const int arg) {
	_ui_action = action;
	_ui_action_arg = arg;
}

UiAction GUI::take_action(int& arg) {
	const UiAction action = _ui_action;
	arg = _ui_action_arg;
	_ui_action = UiAction::none;
	return action;
}

void GUI::notify(const Txt message) {
	_message = message;
	_message_until = clock() + MESSAGE_TIME;
}

void GUI::set_minutes(const int minutes) {
	_initial_time_white = _initial_time_black = _time_white = _time_black = minutes * 60000;
}

void GUI::toggle_zero(const bool white) {
	const bool zero = !is_zero(white);
	(white ? _white_player : _black_player) = zero ? _grogros_zero_name : white ? "White" : "Black";
	(white ? _white_title : _black_title) = zero ? "BOT" : "";
	(white ? _white_elo : _black_elo) = zero ? _grogros_zero_elo : "?";
	(white ? _white_url : _black_url) = zero ? "https://images.chesscomfiles.com/uploads/v1/user/284728633.4af59e2f.50x50o.0c8cdf830b69.png" : "";
	(white ? _white_country : _black_country) = zero ? "57" : "";
	debug_log("[toggle] %s player: %s", white ? "White" : "Black", (white ? _white_player : _black_player).c_str());
}

bool GUI::is_zero(const bool white) const { return (white ? _white_player : _black_player) == _grogros_zero_name; }

// Name, captured pieces and clock of one side
void GUI::draw_player_row(const bool white, const float y_mid) {
	const string& name = white ? _white_player : _black_player;
	const string& title = white ? _white_title : _black_title;
	const Rectangle dot = _ui.page.map({ _layout.board.x + 10.0f, y_mid, 11.0f, 0.0f });
	draw_circle(dot.x, dot.y, dot.width, white ? _board_color_light : _board_color_dark);
	_ui.icon(title == "BOT" ? Icon::bot : Icon::user, _layout.board.x + 3.0f, y_mid, 14.0f, white ? BLACK : WHITE);
	const string shown = is_zero(white) ? "GrogrosZero" : name == "White" ? tr(Txt::white) : name == "Black" ? tr(Txt::black) : name;
	const string fitted = _ui.ellipsis(shown, 260.0f, S::body, true);
	const float name_x = _layout.board.x + 28.0f;
	_ui.text(fitted, name_x, y_mid, S::body, ui::TEXT, true);

	// Captured pieces, then the material lead
	float x = name_x + _ui.text_width(fitted, S::body, true) + 12.0f;
	const float mini = _mini_piece_size / _ui.page.scale;
	const int* missing = white ? _missing_b_material : _missing_w_material;
	for (int i = 1; i < 6; i++) {
		for (int j = 0; j < missing[i]; j++) {
			const Rectangle at = _ui.page.map({ x, y_mid - mini / 2.0f, mini, mini });
			draw_texture(_mini_piece_textures[i - 1 + (white ? 6 : 0)], at.x, at.y, WHITE);
			x += mini / 2.0f;
		}
		if (missing[i] > 0) x += mini;
	}
	const int lead = _board->material_difference() * (white ? 1 : -1);
	if (lead > 0) _ui.text("+" + to_string(lead), x, y_mid, S::small, ui::DIM);

	// Clock: a click edits it (milliseconds, keypad digits, Enter)
	TextBox& clock_box = white ? _white_time_text_box : _black_time_text_box;
	clock_t& time_left = white ? _time_white : _time_black;
	const auto show = [&] { clock_box.text = clock_to_string(clock_box.value); };
	if (!clock_box.active) { clock_box.value = time_left; show(); }
	update_text_box(clock_box);
	if (!clock_box.active) { time_left = clock_box.value; show(); }
	const bool to_move = _board->_player == white;
	const float w = max(58.0f, _ui.text_width(clock_box.text, S::body, true) + 26.0f);
	const Rectangle r = { _layout.board.x + _layout.board.width - w, y_mid - 14.0f, w, 28.0f };
	const Rectangle px = _ui.page.map(r);
	clock_box.set_rect(px.x, px.y, px.width, px.height);
	_ui.box(r, ui::R_BUTTON, to_move ? ui::CHANCE_WHITE : ui::TILE_RAISED, clock_box.active ? ui::ACCENT : to_move ? ui::CHANCE_WHITE : ui::LINE);
	_ui.text(clock_box.text, r.x + w / 2.0f, y_mid, S::body, to_move ? ui::ON_ACCENT : ui::TEXT, true, Al::center);
}

// Evaluation of the best line, or the static one while it is better and moves remain unexplored
Evaluation GUI::shown_evaluation() const {
	Evaluation best = _tree_snapshot.display_evaluation(), still = _tree_snapshot.static_evaluation;
	const bool all_explored = _tree_snapshot.children_count == _tree_snapshot.got_moves;
	return !all_explored && (_board->_player ? still > best : still < best) ? still : best;
}

// Everything around the board
void GUI::draw_panel() {
	update_time();
	_current_fen = _board->to_fen();
	update_global_pgn();

	const bool white_below = _board_orientation;
	draw_player_row(!white_below, _layout.row_top);
	draw_player_row(white_below, _layout.row_bottom);

	// Evaluation of the position: hidden with the arrows (playing without help)
	const bool analysed = _tree_snapshot.valid && !_tree_snapshot.best_move.is_null_move();
	if (analysed) {
		const Evaluation shown = shown_evaluation();
		_global_eval = (float)shown._value;
		_global_eval_text = eval_label(shown._value, _board->is_eval_mate(shown._value));
		_wdl = shown._wdl;
	}
	if (analysed && _drawing_arrows) draw_eval_bar(_layout.bar);
	else _ui.box(_layout.bar, 0.0f, ui::TILE, NO_BORDER);

	// Tabs: one row, or two when the column is narrow
	const UiLayout& l = _layout;
	const float x0 = l.column_x, right = l.column_right();
	constexpr int TABS = (int)UiTab::count;
	struct { UiTab tab; Icon icon; Txt label; } const tabs[TABS] = { { UiTab::play, Icon::play, Txt::play }, { UiTab::analysis, Icon::chart, Txt::analysis },
		{ UiTab::position, Icon::board, Txt::position }, { UiTab::tests, Icon::flask, Txt::tests }, { UiTab::settings, Icon::gear, Txt::settings } };
	const int per_row = l.narrow ? 3 : TABS;
	float tab_y = l.tile_y - 12.0f - 48.0f - (l.narrow ? 52.0f : 0.0f);
	for (int from = 0; from < TABS; from += per_row, tab_y += 52.0f) {
		// Same width for all, or what each name needs when the column is narrow
		const int to = min(TABS, from + per_row), count = to - from;
		const float room = min(l.column_w, TAB_W) - 4.0f * (count - 1), icon = l.narrow ? 16.0f : 20.0f;
		float needed = 0.0f;
		for (int i = from; i < to; i++) needed += _ui.button_width(tr(tabs[i].label), "");
		float x = x0;
		for (int i = from; i < to; i++) {
			const float w = l.narrow ? _ui.button_width(tr(tabs[i].label), "") + (room - needed) / count : room / count;
			if (_ui.button({ x, tab_y, w, 48.0f }, tabs[i].icon, tr(tabs[i].label), "", _tab == tabs[i].tab ? St::on : St::ghost, icon)) _tab = tabs[i].tab;
			x += w + 4.0f;
		}
	}

	// Wide window: the small tabs leave room for the report beside them. Outside the Analysis tab
	// it hides with the arrows, like the chances bar
	Rectangle tile = { x0, l.tile_y, l.column_w, l.tile_bottom - l.tile_y };
	const auto draw_report_tile = [&](const Rectangle& r, const bool with_pgn) {
		_ui.box(r, ui::R_TILE, ui::TILE, ui::LINE);
		draw_report({ r.x + 12.0f, r.y + 10.0f, r.width - 24.0f, r.height - 20.0f }, analysed && (_tab == UiTab::analysis || _drawing_arrows), with_pgn);
	};
	if (l.kind == UiLayout::Kind::wide && _tab != UiTab::analysis && l.column_w >= TAB_W + 300.0f) {
		tile.width = TAB_W;
		draw_report_tile({ x0 + TAB_W + GAP, tile.y, l.column_w - TAB_W - GAP, tile.height }, _tab != UiTab::play);
	}
	// Settings has no main button: its tile goes down to the navigation row
	if (_tab == UiTab::settings && l.kind != UiLayout::Kind::wide) tile.height = l.primary_y + PRIMARY_H - tile.y;
	if (_tab != UiTab::analysis) _ui.box(tile, ui::R_TILE, ui::TILE, ui::LINE);
	switch (_tab) {
	case UiTab::play: draw_play_tab(tile); break;
	case UiTab::analysis: draw_analysis_tab(analysed); break;
	case UiTab::position: draw_position_tab(tile); break;
	case UiTab::settings: draw_settings_tab(tile); break;
	case UiTab::tests: draw_tests_tab(tile); break;
	default: break;
	}
	if (l.kind == UiLayout::Kind::below) draw_report_tile(l.report, false);

	// Navigation in the game, on every tab
	const float key_w = _ui.button_width("", "\xE2\x86\x90");
	const float flip_w = _ui.button_width(tr(Txt::flip), "F"), nav_w = 116.0f + 2.0f * key_w;
	const float nav_x = l.kind == UiLayout::Kind::wide ? right - flip_w - GAP - nav_w : x0;
	if (_ui.button({ nav_x, l.nav_y, 46.0f, BUTTON_H }, Icon::first, "", "")) ask(UiAction::first);
	if (_ui.button({ nav_x + 54.0f, l.nav_y, key_w, BUTTON_H }, Icon::prev, "", "\xE2\x86\x90")) ask(UiAction::prev);
	if (_ui.button({ nav_x + 62.0f + key_w, l.nav_y, key_w, BUTTON_H }, Icon::next, "", "\xE2\x86\x92")) ask(UiAction::next);
	if (_ui.button({ nav_x + 70.0f + 2.0f * key_w, l.nav_y, 46.0f, BUTTON_H }, Icon::last, "", "")) ask(UiAction::last);
	const Rectangle flip = l.narrow ? Rectangle{ x0, l.nav_y + 48.0f, flip_w, BUTTON_H } : Rectangle{ right - flip_w, l.nav_y, flip_w, BUTTON_H };
	if (_ui.button(flip, Icon::flip, tr(Txt::flip), "F")) ask(UiAction::flip);

	// Bottom of the page: FEN on the left, speed of the display and title on the right
	const string title = "GROGROS CHESS";
	const float title_x = l.page_w - 16.0f - _ui.text_width(title, S::body, true);
	_ui.text(title, title_x, l.bottom_y, S::body, ui::TEXT, true);
	const Rectangle head = _ui.page.map({ title_x - 32.0f, l.bottom_y - 13.0f, 26.0f, 26.0f });
	draw_texture(_grogros_texture, head.x, head.y, WHITE);
	const string fps = "FPS: " + to_string(GetFPS());
	const float fps_x = title_x - 48.0f - _ui.text_width("FPS: 000", S::small);
	_ui.text(fps, fps_x, l.bottom_y, S::small, ui::TEXT);
	float fen_room = fps_x - 12.0f - l.board.x;

	// One short line: result of the last action, or why the bot does not move. Between the navigation
	// and "Flip", else on the bottom line
	const bool bot_waits = !_time && (is_zero(true) || is_zero(false));
	if (clock() < _message_until || bot_waits) {
		const string message = tr(clock() < _message_until ? _message : Txt::bot_waits);
		if (l.kind == UiLayout::Kind::normal) {
			const float from = x0 + nav_w + GAP, to = flip.x - GAP;
			_ui.text(_ui.ellipsis(message, to - from, S::small), (from + to) / 2.0f, l.nav_y + BUTTON_H / 2.0f, S::small, ui::DIM, false, Al::center);
		}
		else {
			_ui.text(message, fps_x - 16.0f, l.bottom_y, S::small, ui::ACCENT_TEXT, false, Al::right);
			fen_room -= _ui.text_width(message, S::small) + 16.0f;
		}
	}
	_ui.text(_ui.ellipsis(_current_fen, fen_room, S::small), l.board.x, l.bottom_y, S::small, ui::DIM);
}

// The three figures are the evaluation, the expected score and the evaluation this score stands for
void GUI::draw_eval_bar(const Rectangle& bar) {
	const Rectangle r = _ui.page.map(bar);
	const bool white_below = _board_orientation;
	draw_rectangle(r.x, r.y, r.width, r.height, ui::CHANCE_BLACK);
	const float white_h = _wdl.win_chance * r.height, draw_h = _wdl.draw_chance * r.height;
	draw_rectangle(r.x, white_below ? r.y + r.height - white_h : r.y, r.width, white_h, ui::CHANCE_WHITE);
	draw_rectangle(r.x, white_below ? r.y + r.height - white_h - draw_h : r.y + white_h, r.width, draw_h, ui::CHANCE_DRAW);

	// At the end of the side that is better, in the colour of the other one
	const bool white_better = _global_eval >= 0.0f, at_bottom = white_better == white_below;
	const float avg = _tree_snapshot.avg_score;
	const string figures[3] = { _global_eval_text, score_string(avg), get_renormalized_evaluation(avg) };
	const float line_h = 0.42f * r.width;
	float y = at_bottom ? r.y + r.height - 3.0f * line_h - 0.15f * r.width : r.y + 0.15f * r.width;
	for (const string& f : figures) {
		float size = 0.40f * r.width;
		const float w = MeasureTextEx(_text_font, f.c_str(), size, 0.0f).x;
		if (w > 0.92f * r.width) size *= 0.92f * r.width / w;
		const Vector2 box = MeasureTextEx(_text_font, f.c_str(), size, 0.0f);
		DrawTextEx(_text_font, f.c_str(), { r.x + (r.width - box.x) / 2.0f, y + (line_h - box.y) / 2.0f }, size, 0.0f, white_better ? BLACK : WHITE);
		y += line_h;
	}
}

// Scrolling text; page_rect on the page, size in page pixels
void GUI::draw_text_area(const string& text, const Rectangle& page_rect, const float size, float* slider) {
	const Rectangle r = _ui.page.map(page_rect);
	slider_text(text, r.x, r.y, r.width, r.height, size * _ui.page.scale, slider, ui::TEXT, 6.0f * _ui.page.scale);
}

void GUI::draw_play_tab(const Rectangle& tile) {
	const float x0 = tile.x + PAD, right = tile.x + tile.width - PAD, bottom = tile.y + tile.height;
	const bool narrow = tile.width < 500.0f;
	_ui.text(tr(Txt::players), x0, tile.y + 26.0f, S::body, ui::TEXT, true);
	const Icon who[2] = { Icon::user, Icon::bot };
	const string names[2] = { tr(Txt::human), "GrogrosZero" };
	for (int row = 0; row < 2; row++) {
		const bool white = row == 1;
		const float y = tile.y + (white ? narrow ? 107.0f : 119.0f : 63.0f);
		_ui.text(tr(white ? Txt::white : Txt::black), x0, y, S::body, ui::TEXT);
		float w[2];
		for (int i = 0; i < 2; i++) w[i] = _ui.text_width(names[i], S::body, true) + (narrow ? 20.0f : 46.0f);
		float x = narrow ? right - w[0] - w[1] - 2.0f : x0 + 72.0f;
		_ui.box({ x, y - 20.0f, w[0] + w[1] + 2.0f, 40.0f }, ui::R_BUTTON, ui::TILE_RAISED, ui::LINE);
		x += 1.0f;
		for (int i = 0; i < 2; i++) {
			if (_ui.segment({ x, y - 19.0f, w[i], 38.0f }, names[i], is_zero(white) == (i == 1), i == 0, i == 1, narrow ? nullptr : &who[i]))
				ask(UiAction::toggle_zero, white);
			x += w[i];
		}
		// The arrow of the key is the side of the board where the player sits
		if (!narrow) _ui.key_right(white == _board_orientation ? "Ctrl+\xE2\x86\x93" : "Ctrl+\xE2\x86\x91", right, y);
	}

	float y = tile.y + (narrow ? 146.0f : 173.0f);
	_ui.text(tr(Txt::minutes), x0, y, S::body, ui::TEXT, true);
	_ui.key_right("Num 1-9", right, y);
	const float step = (right - x0 + GAP) / 9.0f, gap = narrow ? 4.0f : GAP;
	for (int m = 1; m <= 9; m++) {
		const Rectangle r = { x0 + (m - 1) * step, y + 17.0f, step - gap, narrow ? 40.0f : 48.0f };
		const bool on = _initial_time_white == m * 60000 && _initial_time_black == m * 60000;
		_ui.box(r, ui::R_BUTTON, _ui.hovered(r) ? ui::LINE : ui::TILE_RAISED, on ? ui::ACCENT : ui::LINE);
		_ui.text(to_string(m), r.x + r.width / 2.0f, r.y + r.height / 2.0f, S::body, on ? ui::ACCENT_TEXT : ui::TEXT, false, Al::center);
		if (_ui.clicked(r)) ask(UiAction::minutes, m);
	}

	y += narrow ? 80.0f : 98.0f;
	_ui.text(tr(Txt::game), x0, y, S::body, ui::TEXT, true);
	struct { Icon icon; Txt label; const char* key; UiAction action; } const buttons[3] = {
		{ Icon::add, Txt::new_game, "Ctrl+N", UiAction::new_game },
		{ Icon::clock, Txt::reset_clock, "R", UiAction::reset_clock },
		{ Icon::puzzle, Txt::puzzle, "Ctrl+P", UiAction::puzzle },
	};
	float x = x0;
	y += narrow ? 18.0f : 22.0f;
	for (auto const& b : buttons) {
		const float w = narrow ? right - x0 : _ui.button_width(tr(b.label), b.key);
		if (_ui.button({ x, y, w, narrow ? 36.0f : BUTTON_H }, b.icon, tr(b.label), b.key)) ask(b.action);
		if (narrow) y += 42.0f;
		else x += w + GAP;
	}
	y += narrow ? 4.0f : 56.0f;
	draw_text_area(_global_pgn, { x0, y, right - x0, bottom - 9.0f - y }, narrow ? 12.0f : 13.0f, &_pgn_slider);

	const bool wide = _layout.kind == UiLayout::Kind::wide;
	if (_ui.button({ tile.x, _layout.primary_y, wide ? main_buttons_width() : tile.width, PRIMARY_H }, _time ? Icon::stop : Icon::play, tr(_time ? Txt::stop_clock : Txt::start_clock), "Space", St::primary, 24.0f))
		ask(UiAction::toggle_clock);
}

// Room of the main buttons: the column, without the navigation when it is on the same row
float GUI::main_buttons_width() const {
	if (_layout.kind != UiLayout::Kind::wide) return _layout.column_w;
	return _layout.column_w - 116.0f - 2.0f * _ui.button_width("", "\xE2\x86\x90") - _ui.button_width(tr(Txt::flip), "F") - 3.0f * GAP;
}

// Main figures of the analysis, the arrows switch and the White / draw / Black chances
void GUI::draw_figures(const Rectangle& tile, const bool analysed) {
	string best = NO_VALUE, eval = NO_VALUE, score = NO_VALUE, depth = NO_VALUE, nodes = NO_VALUE;
	if (analysed) {
		for (auto const& line : _tree_snapshot.lines)
			if (line.best) best = line.label;
		eval = _global_eval_text;
		score = score_string(shown_evaluation()._avg_score);
		depth = to_string(_tree_snapshot.main_depth);
		nodes = int_to_round_string(_tree_snapshot.nodes);
	}
	const float x0 = tile.x + PAD, right = tile.x + tile.width - PAD;
	const bool two_rows = _layout.narrow, one_line = tile.width >= WIDE_FIGURES;
	const pair<string, Txt> numbers[5] = { { best, Txt::best_move }, { eval, Txt::evaluation }, { score, Txt::score }, { depth, Txt::depth }, { nodes, Txt::nodes } };
	float x = x0, y = tile.y + 37.0f;
	for (int i = 0; i < 5; i++) {
		if (two_rows && i == 3) { x = x0; y += 62.0f; }
		_ui.text(numbers[i].first, x, y, S::big, i == 1 ? ui::ACCENT_TEXT : ui::TEXT, true);
		_ui.text(tr(numbers[i].second), x, y + 23.0f, S::small, ui::DIM);
		x += max(_ui.text_width(numbers[i].first, S::big, true), _ui.text_width(tr(numbers[i].second), S::small)) + 18.0f;
	}
	// No key hint when the figures come too close
	const string arrows_key = x > right - _ui.button_width(tr(Txt::arrows), "H") ? "" : "H";
	const float arrows_w = _ui.button_width(tr(Txt::arrows), arrows_key);
	if (_ui.button({ right - arrows_w, y - 25.0f + (two_rows ? 8.0f : 0.0f), arrows_w, BUTTON_H }, Icon::arrow, tr(Txt::arrows), arrows_key, _drawing_arrows ? St::on : St::normal))
		ask(UiAction::arrows);
	if (!analysed) return;
	const float from = one_line ? max(x + 12.0f, x0 + 420.0f) : x0, to = one_line ? right - arrows_w - 24.0f : right;
	y += one_line ? -13.0f : 44.0f;
	_ui.chances({ from, y, to - from, 10.0f }, _wdl.win_chance, _wdl.draw_chance);
	_ui.text(string(tr(Txt::white)) + " " + percent(_wdl.win_chance), from, y + 22.0f, S::small, ui::DIM);
	_ui.text(string(tr(Txt::draw)) + " " + percent(_wdl.draw_chance), (from + to) / 2.0f, y + 22.0f, S::small, ui::DIM, false, Al::center);
	_ui.text(string(tr(Txt::black)) + " " + percent(_wdl.lose_chance), to, y + 22.0f, S::small, ui::DIM, false, Al::right);
}

void GUI::draw_analysis_tab(const bool analysed) {
	const UiLayout& l = _layout;
	const bool below = l.kind == UiLayout::Kind::below;
	// Report below: the tile only holds the figures, then the buttons and the PGN
	const Rectangle tile = { l.column_x, l.tile_y, l.column_w, below ? l.narrow ? 188.0f : 122.0f : l.tile_bottom - l.tile_y };
	_ui.box(tile, ui::R_TILE, ui::TILE, ui::LINE);
	draw_figures(tile, analysed);
	const float bottom = tile.y + tile.height, small_y = bottom - 48.0f;
	const float top = tile.y + (tile.width >= WIDE_FIGURES ? 84.0f : 120.0f);
	if (l.kind == UiLayout::Kind::wide || (!below && _show_details)) {
		const Rectangle r = { tile.x + PAD, top, tile.width - 2.0f * PAD, small_y - 8.0f - top };
		draw_report(r, analysed, true);
	}
	else if (!below) draw_lines({ tile.x + 1.0f, tile.y + 131.0f, tile.width - 2.0f, 220.0f });

	// Main buttons: side by side, one above the other in a narrow column
	const float main_w = main_buttons_width(), w = l.narrow ? main_w : (main_w - GAP) / 2.0f;
	const float main_y = below ? bottom + 10.0f : l.primary_y;
	if (_ui.button({ tile.x, main_y, w, PRIMARY_H }, _grogros_analysis ? Icon::stop : Icon::play, tr(_grogros_analysis ? Txt::stop : Txt::analyze),
		_grogros_analysis ? "Ctrl+H" : "Ctrl+G", St::primary, 24.0f))
		ask(_grogros_analysis ? UiAction::stop : UiAction::analyze);
	const Rectangle best = { l.narrow ? tile.x : tile.x + w + GAP, l.narrow ? main_y + PRIMARY_H + GAP : main_y, w, PRIMARY_H };
	if (_ui.button(best, Icon::best, tr(Txt::play_best), "P", St::normal, 24.0f)) ask(UiAction::play_best);

	struct { Icon icon; Txt label; const char* key; UiAction action; } const buttons[3] = {
		{ Icon::trash, Txt::clear, "Del", UiAction::clear },
		{ Icon::branch, Txt::promote, "Ctrl+L", UiAction::promote },
		{ Icon::chart, _show_details ? Txt::table : Txt::details, "", UiAction::none },
	};
	float x = below ? tile.x : tile.x + PAD, y = below ? best.y + PRIMARY_H + 10.0f : small_y;
	// Narrow column: the first two share a row, without their key hints when these do not fit
	const float first_two = _ui.button_width(tr(buttons[0].label), buttons[0].key) + _ui.button_width(tr(buttons[1].label), buttons[1].key) + GAP;
	const bool keys = !l.narrow || first_two <= l.column_w;
	for (int i = 0; i < 3; i++) {
		auto const& b = buttons[i];
		const char* key = keys ? b.key : "";
		const float bw = _ui.button_width(tr(b.label), key);
		if (l.narrow && i == 2) { x = l.column_right() - bw; y = l.nav_y + 48.0f; } // beside "Flip"
		if (_ui.button({ x, y, bw, BUTTON_H }, b.icon, tr(b.label), key)) {
			if (b.action == UiAction::none) _show_details = !_show_details;
			else ask(b.action);
		}
		x += bw + GAP;
	}
	if (!below) return;
	const float pgn_y = best.y + PRIMARY_H + 10.0f + BUTTON_H + 10.0f;
	const Rectangle pgn = { tile.x, pgn_y, tile.width, l.nav_y - 10.0f - pgn_y };
	_ui.box(pgn, ui::R_BUTTON, ui::TILE, ui::LINE);
	draw_text_area(_global_pgn, { pgn.x + 10.0f, pgn.y + 6.0f, pgn.width - 20.0f, pgn.height - 12.0f }, 12.0f, &_pgn_slider);
}

// Table of the best lines
void GUI::draw_lines(const Rectangle& r) {
	if (_tree_snapshot.lines.empty() || !_tree_snapshot.valid) {
		_ui.icon(Icon::chart, r.x + r.width / 2.0f - 24.0f, r.y + 73.0f, 48.0f, ui::LINE_STRONG);
		_ui.text(tr(Txt::no_analysis), r.x + r.width / 2.0f, r.y + 117.0f, S::body, ui::DIM, false, Al::center);
		return;
	}
	const float right = r.x + r.width, row_h = min(44.0f, r.height / _tree_snapshot.lines.size());
	float y = r.y;
	for (auto const& line : _tree_snapshot.lines) {
		_ui.box({ r.x, y, r.width, 1.0f }, 0.0f, ui::LINE, NO_BORDER);
		if (line.best) _ui.box({ r.x, y + 1.0f, r.width, row_h - 1.0f }, 0.0f, ui::TILE_RAISED, NO_BORDER);
		const float mid = y + row_h / 2.0f;
		_ui.text(line.label, r.x + 11.0f, mid, S::body, ui::TEXT, true);
		_ui.text(eval_label(line.value, line.mate), r.x + 83.0f, mid, S::body, line.best ? ui::ACCENT_TEXT : ui::TEXT, true);
		_ui.text(_ui.ellipsis(line.line, r.width - 362.0f, S::small), r.x + 151.0f, mid, S::small, ui::DIM);
		_ui.chances({ right - 192.0f, mid - 4.0f, 120.0f, 8.0f }, line.wdl.win_chance, line.wdl.draw_chance);
		_ui.text(percent(line.share), right - 11.0f, mid, S::small, ui::DIM, false, Al::right);
		y += row_h;
	}
}

// Everything the engine reports (the FEN is at the bottom of the page)
void GUI::draw_report(const Rectangle& r, const bool analysed, const bool with_pgn) {
	const float bottom = r.y + r.height;
	string variants = _tree_snapshot.exploration_variants;
	if (!analysed)
		variants = "CONTROLS\nCTRL-G: start GrogrosZero analysis\nCTRL-H: stop GrogrosZero analysis\nH: show / hide the arrows\nY/Z: cycle forced exploration (OFF/1024/256/64/16)"
			"\n\nBinding chess.com:\n- Auto-click: " + string(_click_bind ? "enabled" : "disabled") + "\n- Binding mode: " + (_binding_full ? "analysis" : _binding_solo ? "play" : "none");

	// Thin: the variations under the evaluation
	if (r.width < 500.0f) {
		const float h = min(300.0f, r.height / 2.0f);
		draw_evaluation({ r.x, r.y, r.width, h }, analysed, false);
		_ui.box({ r.x, r.y + h + 6.0f, r.width, 1.0f }, 0.0f, ui::LINE, NO_BORDER);
		draw_text_area(variants, { r.x, r.y + h + 13.0f, r.width, r.height - h - 13.0f }, 12.0f, &_variants_slider);
		return;
	}

	const bool columns = r.width >= 880.0f; // the text report has its own column
	float x = r.x;
	const auto next_column = [&](const float w) {
		x += w;
		_ui.box({ x + 8.0f, r.y, 1.0f, r.height }, 0.0f, ui::LINE, NO_BORDER);
		x += 16.0f;
	};
	const float eval_w = columns ? 260.0f : 232.0f;
	draw_evaluation({ x, r.y, eval_w, r.height }, analysed, columns);
	next_column(eval_w);
	if (columns && _show_details) {
		draw_text_area(report_text(analysed), { x, r.y, 215.0f, r.height }, 11.0f, &_details_slider);
		next_column(215.0f);
	}
	// PGN: last column when there is room, else under the variations
	const float right = r.x + r.width;
	const bool pgn_column = with_pgn && right - x >= 480.0f + (_show_details ? 0.0f : 200.0f), pgn_under = with_pgn && !pgn_column;
	const float pgn_x = pgn_column ? right - 0.3f * (right - x) : right;
	const Rectangle lines = { x, r.y, (pgn_column ? pgn_x - 16.0f : right) - x, pgn_under ? r.height - 90.0f : r.height };
	if (_show_details || !analysed) draw_text_area(variants, lines, 12.0f, &_variants_slider);
	else draw_lines(lines);
	if (pgn_column) {
		x = pgn_x - 16.0f;
		next_column(0.0f);
		draw_text_area(_global_pgn, { pgn_x, r.y, right - pgn_x, r.height }, 12.0f, &_pgn_slider);
	}
	if (pgn_under) {
		_ui.box({ x, bottom - 85.0f, right - x, 1.0f }, 0.0f, ui::LINE, NO_BORDER);
		draw_text_area(_global_pgn, { x, bottom - 80.0f, right - x, 80.0f }, 12.0f, &_pgn_slider);
	}
}

void GUI::draw_evaluation(const Rectangle& r, const bool analysed, const bool report_beside) {
	constexpr float HEAD_H = 22.0f, FOOT_H = 34.0f;
	const float right = r.x + r.width, bottom = r.y + r.height;
	// Components of the static evaluation, computed once per position
	if (analysed && !_board->_displayed_components) evaluate_position(true, true);
	const vector<EvalTheme> themes = analysed ? eval_themes(_eval_components) : vector<EvalTheme>();
	if (themes.empty()) {
		// In the other column when there is one
		if (!report_beside) draw_text_area(report_text(analysed), r, 11.0f, &_details_slider);
		else _ui.text(tr(Txt::no_analysis), r.x + r.width / 2.0f, r.y + r.height / 2.0f, S::body, ui::DIM, false, Al::center);
		return;
	}

	// The terms of a theme, or the whole report: a click on the title goes back to the bars
	if (_eval_view == EvalView::terms || (_eval_view == EvalView::report && !report_beside)) {
		const bool terms = _eval_view == EvalView::terms;
		const EvalTheme& theme = themes[_open_theme];
		const Rectangle head = { r.x, r.y, r.width, 28.0f };
		const float mid = head.y + head.height / 2.0f;
		_ui.box(head, 6.0f, _ui.hovered(head) ? ui::LINE : ui::TILE_RAISED, ui::LINE);
		_ui.icon(Icon::prev, r.x + 6.0f, mid, 16.0f, ui::TEXT);
		_ui.text(tr(terms ? THEMES[_open_theme] : Txt::report), r.x + 28.0f, mid, S::small, ui::TEXT, true);
		if (terms) _ui.text(signed_label(theme.total), right - 8.0f, mid, S::small, theme.total ? ui::ACCENT_TEXT : ui::DIM, true, Al::right);
		const Rectangle body = { r.x, r.y + 34.0f, r.width, r.height - 34.0f };
		if (terms) draw_text_area(theme.terms, body, 12.0f, &_terms_slider);
		else draw_text_area(report_text(analysed), body, 11.0f, &_details_slider);
		if (_ui.clicked(head)) _eval_view = EvalView::bars;
		return;
	}

	// One bar per theme: Black's to the left, White's to the right
	_ui.text(tr(Txt::black), r.x, r.y + 7.0f, S::small, ui::DIM, true);
	_ui.text(tr(Txt::white), right, r.y + 7.0f, S::small, ui::DIM, true, Al::right);
	const float axis = r.x + 0.61f * r.width, half = 0.22f * r.width;
	const float row_h = min(56.0f, (r.height - HEAD_H - FOOT_H - 6.0f) / 8.0f);
	int largest = 50, sum = 0; // half a pawn at least, so a quiet position keeps short bars
	for (const EvalTheme& t : themes) {
		largest = max(largest, abs(t.total));
		sum += t.total;
	}
	for (int i = 0; i < 8; i++) {
		const int v = themes[i].total;
		const Rectangle row = { r.x, r.y + HEAD_H - 4.0f + i * row_h, r.width, row_h };
		const float mid = row.y + row_h / 2.0f, len = half * abs(v) / largest, bar_h = min(26.0f, 0.6f * row_h);
		if (_ui.hovered(row)) _ui.box(row, 4.0f, ui::TILE_RAISED, NO_BORDER);
		if (v != 0) _ui.box({ v > 0 ? axis : axis - max(1.0f, len), mid - bar_h / 2.0f, max(1.0f, len), bar_h }, 3.0f, v > 0 ? ui::CHANCE_WHITE : ui::THEME_BLACK, NO_BORDER);
		_ui.text(tr(THEMES[i]), r.x, mid, S::small, v != 0 ? ui::TEXT : ui::DIM, true);
		_ui.text(signed_label(v), right, mid, S::small, v != 0 ? ui::ACCENT_TEXT : ui::DIM, true, Al::right);
		if (_ui.clicked(row)) {
			_eval_view = EvalView::terms;
			_open_theme = i;
			_terms_slider = 0.0f;
		}
	}
	_ui.box({ axis - 0.5f, r.y + HEAD_H - 4.0f, 1.0f, 8.0f * row_h }, 0.0f, ui::DIM, NO_BORDER);

	// Sum of the themes, and the way to the text report
	const float report_w = report_beside ? 0.0f : _ui.text_width(tr(Txt::report), S::small, true) + 20.0f;
	const Rectangle foot = { r.x, bottom - FOOT_H, r.width - (report_beside ? 0.0f : report_w + 6.0f), FOOT_H };
	const float foot_mid = foot.y + FOOT_H / 2.0f;
	const string value = eval_label(sum, 0);
	_ui.box(foot, 8.0f, ui::TILE_RAISED, ui::LINE);
	_ui.text(value, foot.x + foot.width - 8.0f, foot_mid, S::body, ui::ACCENT_TEXT, true, Al::right);
	_ui.text(_ui.ellipsis(tr(Txt::static_eval), foot.width - 22.0f - _ui.text_width(value, S::body, true), S::small), foot.x + 8.0f, foot_mid, S::small, ui::DIM);
	if (report_beside) return;
	const Rectangle report = { right - report_w, foot.y, report_w, FOOT_H };
	_ui.box(report, 8.0f, _ui.hovered(report) ? ui::LINE : ui::TILE_RAISED, ui::LINE);
	_ui.text(tr(Txt::report), report.x + report_w / 2.0f, foot_mid, S::small, ui::TEXT, true, Al::center);
	if (_ui.clicked(report)) _eval_view = EvalView::report;
}

string GUI::report_text(const bool analysed) {
	const TreeSnapshot& s = _tree_snapshot;
	const string head = "SEARCH PARAMETERS\nalpha: " + to_string(_alpha) + "\nbeta: " + to_string(_beta) + "\ngamma: " + to_string(_gamma)
		+ "\nq_depth: " + to_string(_quiescence_depth)
		+ "\nTT main search: " + (_tt_main_search ? "true" : "false") + " (I)\nTT node DAG: " + (_tt_node_dag ? "true" : "false") + " (O)"
		+ "\nForced: " + (g_forced_every >= FORCED_OFF ? string("OFF") : to_string(g_forced_every)) + " (Y/Z)";
	const string worker = worker_status_text(_compute_running.load(std::memory_order_acquire), _worker_blocked_full.load(std::memory_order_acquire), s.iterations);
	if (!analysed) return worker + "\n\n" + head;

	// Components of the static evaluation, computed once per position
	if (!_board->_displayed_components) evaluate_position(true, true);
	const Evaluation e = shown_evaluation();
	return worker
		+ "\nTime: " + clock_to_string(s.time_spent, true)
		+ "\nDepth: " + to_string(s.main_depth)
		+ "\nQdepth: " + (s.iterations == 0 ? to_string(s.quiescence_depth) : "N/A")
		+ "\nEval: " + _global_eval_text
		+ "\nConfidence: " + to_string(100 - (int)(100 * e._uncertainty)) + "%"
		+ "\nWinnable: " + to_string((int)(e._winnable_white * 100)) + "% / " + to_string((int)(e._winnable_black * 100)) + "%"
		+ "\n" + e._wdl.to_string() + "\nScore: " + score_string(e._avg_score)
		+ "\nTree nodes: " + int_to_round_string(s.nodes) + " (" + int_to_round_string((int)s.nps) + " N/s avg)"
		+ "\nIterations: " + int_to_round_string(s.iterations) + " (" + int_to_round_string((int)s.ips) + " I/s avg)"
		+ "\nForced explorations: " + to_string((long long)g_forced_fired)
		+ "\n\nSTATIC EVAL\n" + _eval_components
		+ "\n" + s.tt_stats
		+ "\n" + buffer_status_text(s.arena_boards_used, s.arena_boards_cap, s.arena_nodes_used, s.arena_nodes_cap, s.tt_used, s.tt_cap, s.nodemap_used)
		+ "\n\n" + head;
}

void GUI::draw_position_tab(const Rectangle& tile) {
	struct Item { Icon icon; Txt label; const char* key; UiAction action; };
	const bool narrow = tile.width < 500.0f;
	const float x0 = tile.x + PAD, w = narrow ? tile.width - 2.0f * PAD : (tile.width - 2.0f * PAD - GAP) / 2.0f;
	const int per_row = narrow ? 1 : 2;
	float narrow_y = tile.y + 20.0f;
	const auto section = [&](const float at, const Txt title, const initializer_list<Item> items) {
		const float y = narrow ? narrow_y : tile.y + at, h = narrow ? 36.0f : BUTTON_H, step = h + (narrow ? 5.0f : GAP);
		_ui.text(tr(title), x0, y, S::body, ui::TEXT, true);
		int i = 0;
		for (const Item& it : items) {
			const Rectangle r = { x0 + (i % per_row) * (w + GAP), y + (narrow ? 14.0f : 21.0f) + (i / per_row) * step, w, h };
			if (_ui.button(r, it.icon, tr(it.label), it.key)) ask(it.action);
			i++;
		}
		narrow_y += 32.0f + step * items.size();
	};
	section(26.0f, Txt::clipboard, { { Icon::paste, Txt::paste_fen, "V", UiAction::paste_fen }, { Icon::copy, Txt::copy_fen, "X", UiAction::copy_fen }, { Icon::copy, Txt::copy_pgn, "C", UiAction::copy_pgn } });
	section(169.0f, Txt::files, { { Icon::save, Txt::save, "S", UiAction::save }, { Icon::paste, Txt::load, "L", UiAction::load }, { Icon::camera, Txt::screenshot, "Tab", UiAction::screenshot } });
	section(312.0f, Txt::other, { { Icon::puzzle, Txt::puzzle, "Ctrl+P", UiAction::puzzle }, { Icon::globe, Txt::chesscom, "Q", UiAction::chesscom } });
	const float primary_w = _layout.kind == UiLayout::Kind::wide ? main_buttons_width() : tile.width;
	if (_ui.button({ tile.x, _layout.primary_y, primary_w, PRIMARY_H }, Icon::add, tr(Txt::new_game), "Ctrl+N", St::primary, 24.0f))
		ask(UiAction::new_game);
}

void GUI::draw_settings_tab(const Rectangle& tile) {
	const float x0 = tile.x + PAD, right = tile.x + tile.width - PAD, top = tile.y;
	const bool narrow = tile.width < 500.0f;
	const float shift = narrow ? 44.0f : 0.0f; // the periods go under their label
	const auto toggle = [&](const float y, const Icon icon, const Txt label, const char* key, const bool on, const UiAction action) {
		if (_ui.toggle_row(x0, right, top + y, icon, tr(label), key, on)) ask(action);
	};
	_ui.text(tr(Txt::search), x0, top + 26.0f, S::body, ui::TEXT, true);
	toggle(57.0f, Icon::branch, Txt::graph, "O", _tt_node_dag, UiAction::graph);
	toggle(101.0f, Icon::save, Txt::main_table, "I", _tt_main_search, UiAction::main_table);

	float y = top + 147.0f;
	_ui.icon(Icon::chart, x0, y, 20.0f, ui::TEXT);
	_ui.text(tr(Txt::forced), x0 + 28.0f, y, S::body, ui::TEXT);
	const int periods[5] = { FORCED_OFF, 1024, 256, 64, 16 };
	float w[5], total = 0.0f;
	for (int i = 0; i < 5; i++) {
		w[i] = _ui.text_width(i == 0 ? tr(Txt::off) : to_string(periods[i]), S::body, true) + 24.0f;
		total += w[i];
	}
	float x = right - total - 2.0f;
	_ui.key_right("Y", narrow ? right : x - GAP, y);
	y += shift;
	_ui.box({ x, y - 20.0f, total + 2.0f, 40.0f }, ui::R_BUTTON, ui::TILE_RAISED, ui::LINE);
	x += 1.0f;
	for (int i = 0; i < 5; i++) {
		const bool on = i == 0 ? g_forced_every >= FORCED_OFF : g_forced_every == periods[i];
		if (_ui.segment({ x, y - 19.0f, w[i], 38.0f }, i == 0 ? tr(Txt::off) : to_string(periods[i]), on, i == 0, i == 4)) ask(UiAction::forced, periods[i]);
		x += w[i];
	}

	toggle(193.0f + shift, Icon::bolt, Txt::boost, "Ctrl+B", get_boost_mode(), UiAction::boost);
	_ui.text(tr(Txt::site_link), x0, top + 241.0f + shift, S::body, ui::TEXT, true);
	toggle(272.0f + shift, Icon::link, Txt::follow_board, "Ctrl+Q", _binding_full, UiAction::follow_board);
	toggle(316.0f + shift, Icon::bot, Txt::auto_play, "Ctrl+A", _click_bind, UiAction::auto_play);
	_ui.text(tr(Txt::window), x0, top + 363.0f + shift, S::body, ui::TEXT, true);
	toggle(394.0f + shift, Icon::full, Txt::full_screen, "F11", IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE), UiAction::full_screen);
}
