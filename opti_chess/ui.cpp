// Widgets of the GUI panel, declared in ui.h.
#include "ui.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace {
	constexpr float PAGE_PX[3] = { 12.0f, 15.0f, 26.0f };
	// raylib sizes a font by ascent + descent, the page by its em (Montserrat: 0.968 + 0.251)
	constexpr float EM_TO_LINE = 1.219f;
	constexpr int ICON_CELL = 96;
	constexpr float ICON_GAP = 8.0f;
	constexpr float PAD = 12.0f;
	constexpr float BORDER = 1.0f;

	double channel(const unsigned char v) {
		const double c = v / 255.0;
		return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
	}
	double luminance(const Color c) { return 0.2126 * channel(c.r) + 0.7152 * channel(c.g) + 0.0722 * channel(c.b); }
	bool inside(const Vector2 p, const Rectangle& r) {
		return p.x >= r.x && p.x < r.x + r.width && p.y >= r.y && p.y < r.y + r.height;
	}
	Color mix(const Color a, const Color b, const float t) {
		const auto m = [t](unsigned char x, unsigned char y) { return (unsigned char)(x + (y - x) * t); };
		return { m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), a.a };
	}
}

double ui::contrast(const Color a, const Color b) {
	const double la = luminance(a), lb = luminance(b);
	return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

UiPage UiPage::fit(const int window_w, const int window_h, const float page_w, const float page_h) {
	UiPage p;
	p.scale = std::min(window_w / page_w, window_h / page_h);
	p.x = (window_w - page_w * p.scale) / 2.0f;
	p.y = (window_h - page_h * p.scale) / 2.0f;
	return p;
}

UiLayout UiLayout::for_window(const int window_w, const int window_h) {
	constexpr float BELOW_UNDER = 1.36f; // under this ratio the board is larger with the report below it
	constexpr float WIDE_FROM = 1.95f;   // a maximized 16:9 window (1920x1017, 1.89) stays normal
	constexpr float WIDEST = 32.0f / 9.0f;
	constexpr float SIDE = 1000.0f;      // shorter side of the page, report below
	constexpr float NARROW_UNDER = 600.0f;
	UiLayout l;
	if (window_w <= 0 || window_h <= 0) return l;
	const float ratio = (float)window_w / window_h;
	if (ratio >= WIDE_FROM) {
		l.kind = Kind::wide;
		l.page_w = UI_PAGE_H * std::min(ratio, WIDEST);
		l.column_w = l.page_w - 16.0f - l.column_x;
		// The main buttons and the navigation share one row
		l.tile_bottom = 616.0f;
		l.primary_y = 628.0f;
		l.nav_y = 636.0f;
	}
	else if (ratio < BELOW_UNDER) {
		l.kind = Kind::below;
		l.page_w = SIDE * std::max(1.0f, ratio);
		l.page_h = SIDE / std::min(1.0f, ratio);
		l.board = { 44.0f, 56.0f, 612.0f, 612.0f };
		l.bar = { 4.0f, 56.0f, 34.0f, 612.0f };
		l.row_bottom = 696.0f;
		l.column_x = 672.0f;
		l.column_w = l.page_w - 8.0f - l.column_x;
		l.narrow = l.column_w < NARROW_UNDER;
		l.tile_y = l.narrow ? 116.0f : 72.0f;
		l.nav_y = l.narrow ? 628.0f : 676.0f;
		l.primary_y = l.nav_y - 64.0f;
		l.tile_bottom = l.primary_y - 8.0f;
		l.bottom_y = l.page_h - 14.0f;
		l.report = { 8.0f, 726.0f, l.page_w - 16.0f, l.page_h - 30.0f - 726.0f };
	}
	return l;
}

void Ui::load(const int window_w, const int window_h, const UiLayout& layout) {
	page = UiPage::fit(window_w, window_h, layout.page_w, layout.page_h);
	if (_icons.id == 0) {
		_icons = LoadTexture("resources/images/ui_icons.png");
		GenTextureMipmaps(&_icons);
		SetTextureFilter(_icons, TEXTURE_FILTER_TRILINEAR);
	}
	// The fonts are drawn at the size they are loaded: Latin-1, arrows of the key hints, ellipsis
	std::vector<int> codepoints;
	for (int c = 32; c < 256; c++) codepoints.push_back(c);
	for (const int c : { 0x153, 0x2013, 0x2019, 0x2026, 0x2190, 0x2191, 0x2192, 0x2193 }) codepoints.push_back(c);
	const float dpi = std::max(1.0f, GetWindowScaleDPI().x);
	const char* files[2] = { "resources/fonts/Montserrat-Medium.ttf", "resources/fonts/Montserrat-Bold.ttf" };
	for (int bold = 0; bold < 2; bold++)
		for (int size = 0; size < 3; size++) {
			Font& f = _fonts[bold][size];
			if (f.texture.id != 0) UnloadFont(f);
			f = LoadFontEx(files[bold], std::max(6, (int)std::lround(font_px((Size)size) * dpi)), codepoints.data(), (int)codepoints.size());
			SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR);
		}
}

void Ui::begin_frame(const bool enabled) {
	_enabled = enabled;
	const Vector2 m = GetMousePosition();
	_mouse = { (m.x - page.x) / page.scale, (m.y - page.y) / page.scale };
	if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) _down_at = _mouse;
	_down = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
	_released = IsMouseButtonReleased(MOUSE_BUTTON_LEFT);
	if (!enabled) _down_at = { -1.0f, -1.0f };
}

bool Ui::hovered(const Rectangle& r) const { return _enabled && inside(_mouse, r); }
bool Ui::pressed(const Rectangle& r) const { return hovered(r) && _down && inside(_down_at, r); }
bool Ui::clicked(const Rectangle& r) const { return hovered(r) && _released && inside(_down_at, r); }

float Ui::font_px(const Size size) const { return PAGE_PX[(int)size] * EM_TO_LINE * page.scale; }

void Ui::box(const Rectangle& r, const float radius, const Color fill, const Color border) {
	const auto rounded = [this](const Rectangle& page_rect, const float page_radius, const Color c) {
		const float side = std::min(page_rect.width, page_rect.height);
		DrawRectangleRounded(page.map(page_rect), side > 0.0f ? std::min(1.0f, 2.0f * page_radius / side) : 0.0f, 12, c);
	};
	if (border.a == 0) {
		rounded(r, radius, fill);
		return;
	}
	rounded(r, radius, border);
	rounded({ r.x + BORDER, r.y + BORDER, r.width - 2 * BORDER, r.height - 2 * BORDER }, radius - BORDER, fill);
}

void Ui::line(const Vector2 from, const Vector2 to, const float width, const Color c) {
	const auto at = [this](const Vector2 p) { return Vector2{ page.x + p.x * page.scale, page.y + p.y * page.scale }; };
	DrawLineEx(at(from), at(to), width * page.scale, c);
}

void Ui::ring(const float x, const float y_mid, const float radius, const Color c) {
	DrawRing({ page.x + x * page.scale, page.y + y_mid * page.scale }, (radius - 1.5f) * page.scale, radius * page.scale, 0.0f, 360.0f, 36, c);
}

float Ui::text_width(const std::string& s, const Size size, const bool bold) const {
	return MeasureTextEx(_fonts[bold][(int)size], s.c_str(), font_px(size), 0.0f).x / page.scale;
}

std::string Ui::ellipsis(const std::string& s, const float max_width, const Size size, const bool bold) const {
	if (text_width(s, size, bold) <= max_width) return s;
	std::string t = s;
	while (!t.empty() && text_width(t + "\xE2\x80\xA6", size, bold) > max_width) {
		while (!t.empty() && ((unsigned char)t.back() & 0xC0) == 0x80) t.pop_back(); // whole UTF-8 character
		if (!t.empty()) t.pop_back();
	}
	while (!t.empty() && t.back() == ' ') t.pop_back();
	return t + "\xE2\x80\xA6";
}

void Ui::text(const std::string& s, const float x, const float y_mid, const Size size, const Color c, const bool bold, const Align align) {
	const float w = align == Align::left ? 0.0f : text_width(s, size, bold);
	const float left = align == Align::center ? x - w / 2.0f : align == Align::right ? x - w : x;
	const float h = font_px(size);
	DrawTextEx(_fonts[bold][(int)size], s.c_str(),
		{ std::round(page.x + left * page.scale), std::round(page.y + y_mid * page.scale - h / 2.0f) }, h, 0.0f, c);
}

void Ui::icon(const Icon i, const float x, const float y_mid, const float size, const Color c) {
	const Rectangle source = { (float)((int)i * ICON_CELL), 0.0f, (float)ICON_CELL, (float)ICON_CELL };
	DrawTexturePro(_icons, source, page.map({ x, y_mid - size / 2.0f, size, size }), { 0.0f, 0.0f }, 0.0f, c);
}

float Ui::key_width(const std::string& key) const { return key.empty() ? 0.0f : text_width(key, Size::small) + 12.0f; }

void Ui::key(const std::string& key, const float x, const float y_mid, const bool on_accent) {
	if (key.empty()) return;
	const Rectangle r = { x, y_mid - 9.0f, key_width(key), 18.0f };
	if (on_accent) box(r, 4.0f, ui::ACCENT, mix(ui::ACCENT, ui::ON_ACCENT, 0.5f));
	else box(r, 4.0f, mix(ui::TILE_RAISED, ui::BG, 0.4f), ui::LINE_STRONG);
	text(key, r.x + r.width / 2.0f, y_mid, Size::small, on_accent ? ui::ON_ACCENT : ui::DIM, false, Align::center);
}

void Ui::key_right(const std::string& key, const float right, const float y_mid) { this->key(key, right - key_width(key), y_mid); }

float Ui::button_width(const std::string& label, const std::string& key) const {
	float w = 2.0f * (PAD + BORDER) + 20.0f;
	if (!label.empty()) w += ICON_GAP + text_width(label, Size::body);
	if (!key.empty()) w += 6.0f + key_width(key);
	return w;
}

bool Ui::button(const Rectangle& r, const Icon i, const std::string& label, const std::string& key, const Style style, const float icon_size) {
	const bool primary = style == Style::primary;
	Color fill = primary ? ui::ACCENT : style == Style::ghost ? ui::BG : ui::TILE_RAISED;
	if (pressed(r)) fill = mix(fill, primary ? ui::ON_ACCENT : ui::BG, 0.25f);
	else if (hovered(r)) fill = mix(fill, ui::TEXT, primary ? 0.2f : 0.08f);
	const Color border = primary ? fill : style == Style::ghost ? (hovered(r) ? ui::LINE : ui::BG) : style == Style::on ? ui::ACCENT : ui::LINE;
	const Color ink = primary ? ui::ON_ACCENT : style == Style::on ? ui::ACCENT_TEXT : ui::TEXT;
	box(r, ui::R_BUTTON, fill, border);

	const float key_w = key_width(key);
	const float room = r.width - 2.0f * PAD - icon_size - ICON_GAP - (key_w > 0.0f ? 6.0f + key_w : 0.0f);
	const std::string shown = label.empty() ? label : ellipsis(label, room, Size::body, primary);
	const float label_w = shown.empty() ? 0.0f : text_width(shown, Size::body, primary);
	float content = icon_size + (shown.empty() ? 0.0f : ICON_GAP + label_w) + (key_w > 0.0f ? 6.0f + key_w : 0.0f);
	float x = r.x + (r.width - content) / 2.0f;
	const float y = r.y + r.height / 2.0f;
	icon(i, x, y, icon_size, ink);
	x += icon_size;
	if (!shown.empty()) {
		x += ICON_GAP;
		text(shown, x, y, Size::body, ink, primary);
		x += label_w;
	}
	if (key_w > 0.0f) this->key(key, x + 6.0f, y, primary);
	return clicked(r);
}

bool Ui::toggle_row(const float x, const float right, const float y_mid, const Icon i, const std::string& label, const std::string& key, const bool on) {
	const Rectangle row = { x, y_mid - 20.0f, right - x, 40.0f }; // the whole row is the target
	const Color ink = hovered(row) ? ui::ACCENT_TEXT : ui::TEXT;
	icon(i, x, y_mid, 20.0f, ink);
	text(label, x + 28.0f, y_mid, Size::body, ink);
	const Rectangle track = { right - 36.0f, y_mid - 10.0f, 36.0f, 20.0f };
	box(track, 10.0f, on ? ui::ACCENT : ui::LINE_STRONG, { 0, 0, 0, 0 });
	box({ track.x + (on ? 18.0f : 2.0f), track.y + 2.0f, 16.0f, 16.0f }, 8.0f, ui::KNOB, { 0, 0, 0, 0 });
	key_right(key, track.x - 8.0f, y_mid);
	return clicked(row);
}

bool Ui::segment(const Rectangle& r, const std::string& label, const bool on, const bool is_first, const bool is_last, const Icon* i) {
	Color fill = on ? ui::ACCENT : ui::TILE_RAISED;
	if (!on && hovered(r)) fill = mix(fill, ui::TEXT, 0.08f);
	box(r, ui::R_BUTTON - BORDER, fill, { 0, 0, 0, 0 });
	// Square corners between two parts
	const float half = r.width / 2.0f;
	if (!is_first) DrawRectangleRec(page.map({ r.x, r.y, half, r.height }), fill);
	if (!is_last) DrawRectangleRec(page.map({ r.x + half, r.y, half, r.height }), fill);
	const Color ink = on ? ui::ON_ACCENT : ui::TEXT;
	const float w = text_width(label, Size::body, on) + (i != nullptr ? 22.0f : 0.0f);
	float x = r.x + (r.width - w) / 2.0f;
	if (i != nullptr) {
		icon(*i, x, r.y + r.height / 2.0f, 16.0f, ink);
		x += 22.0f;
	}
	text(label, x, r.y + r.height / 2.0f, Size::body, ink, on);
	return clicked(r) && !on;
}

void Ui::chances(const Rectangle& r, const float white, const float draw, const bool white_last) {
	const float radius = std::min(r.width, r.height) / 2.0f;
	const float w = std::clamp(white, 0.0f, 1.0f), wd = std::clamp(white + draw, w, 1.0f);
	box(r, radius, ui::CHANCE_BLACK, { 0, 0, 0, 0 });
	// Clipped copies of the same rounded bar keep the round ends
	const auto part = [&](float from, float to, const Color c) {
		if (to <= from) return;
		if (white_last) { const float f = from; from = 1.0f - to; to = 1.0f - f; }
		const bool vertical = r.height > r.width;
		const Rectangle p = page.map(vertical ? Rectangle{ r.x, r.y + from * r.height, r.width, (to - from) * r.height }
			: Rectangle{ r.x + from * r.width, r.y, (to - from) * r.width, r.height });
		const int x = (int)std::floor(p.x), y = (int)std::floor(p.y);
		BeginScissorMode(x, y, (int)std::ceil(p.x + p.width) - x, (int)std::ceil(p.y + p.height) - y);
		box(r, radius, c, { 0, 0, 0, 0 });
		EndScissorMode();
	};
	part(w, wd, ui::CHANCE_DRAW);
	part(0.0f, w, ui::CHANCE_WHITE);
}
