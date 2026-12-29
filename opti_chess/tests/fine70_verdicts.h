#pragma once
// Verdict of Fine #70 for every placement of the kings, by the reference Stockfish (19, checked on 2026-12-29):
// white king on ranks 1 to 4 or on g5, h5, black king on ranks 6 to 8. W White wins, D draw, L Black
// wins, . unknown or illegal. One string per side to move, black king from a6, b6 to h8.
#include <cctype>
#include <string>

struct Fine70Verdicts { const char* white_king; const char* white_to_move; const char* black_to_move; };
inline constexpr Fine70Verdicts FINE70_VERDICTS[] = {
	{ "a1", "WW...DLLWDWDWDDDWDWDWWWW", "DDL.LLLLDDDDDLLLDDDDDDDD" },
	{ "b1", "WW...DLLDWDWWDDDWWWWWWWW", "DDL.LLLLWDWDDLLLDDDDDDDD" },
	{ "c1", "WW...DLLWDWWWDDDWWWWWWWW", "DDL.LLLLDWDWDLLLDDDWDDDD" },
	{ "d1", "WW...DLLWWDWWDDDWWWWWWWW", "WDL.LLLLWDWDDLLLWDDDDDDD" },
	{ "e1", "WW...DDDWWWDWDDDWWWDWWWW", "WWL.LDLLWWDDDDDDWWDDDDDD" },
	{ "f1", "WW...DDDWWWDDDDDWWWDDWWW", "WWL.LDLLWWDDDDDDWWDDDDDD" },
	{ "g1", "WW...DDDWWWDDDDDWWWDDDDD", "WWL.LDLLWWDDDDDDWWDDDDDD" },
	{ "h1", "WW...DDDWWWDDDDDWWWDDDDD", "WWL.LDLLWWDDDDDDWWDDDDDD" },
	{ "a2", "WW...WDDWDWDWWWWWDWDWWWW", "DDL.LDLLDDDDDDDDDDDDDWWW" },
	{ "b2", "WW...WDDWWWWWWWWDWDWWWWW", "WWL.LDLLDDDDWDDDWDWDWWWW" },
	{ "c2", "WW...WDDWWWWWWWWWDWWWWWW", "WWD.DDLLDDDWWDDDDWDWWWWW" },
	{ "d2", "WW...WDDWWWWWWWWWWDWWWWW", "WWD.DDLLWDDDWDDDWDWDWWWW" },
	{ "e2", "WW...WDDWWWDWWWWWWWDWWWW", "WWD.DDLLWWDDDDDDWWDDDWWW" },
	{ "f2", "WW...DDDWWWWDDDDWWWWDWWW", "WWL.LDDDWWWDDDDDWWWDDDDD" },
	{ "g2", "WW...DDDWWWWDDDDWWWWDDDD", "WWL.LDDDWWWDDDDDWWWDDDDD" },
	{ "h2", "WW...DDDWWWWDDDDWWWWDDDD", "WWL.LDDDWWWDDDDDWWWDDDDD" },
	{ "a3", "WW...WDDWDWDWWWWWDWDWWWW", "DDL.LDLLDDDDDDDDDDDDDWWW" },
	{ "b3", "WW...WWWDWDWWWWWWWWWWWWW", "DDL.LWDDWDWDWWWWDDDDWWWW" },
	{ "c3", "WW...WWWWDWWWWWWWWWWWWWW", "DDD.DWDDDWDWWWWWDDDWWWWW" },
	{ "d3", "WW...WWWWWDWWWWWWWWWWWWW", "WDL.LWDDWDWDWWWWWDDDWWWW" },
	{ "e3", "WW...WDDWWWDWWWWWWWDWWWW", "WWD.DDLLWWDDDDDDWWDDDWWW" },
	{ "f3", "WW...DDDWWWWDDDDWWWWDWWW", "WWL.LDDDWWWDDDDDWWWDDDDD" },
	{ "g3", "WW...DDDWWWWWDDDWWWWWWWW", "WWL.LDDDWWWWDDDDWWWWDDDD" },
	{ "h3", "WW...DDDWWWWWDDDWWWWWWWW", "WWL.LDDDWWWWDDDDWWWWDDDD" },
	{ "b4", "DW...WWWWWWWWWWWWWWWWWWW", "........................" },
	{ "c4", "WD...WWWWWWWWWWWWWWWWWWW", "DWD.WWWWDDDWWWWWWWWWWWWW" },
	{ "e4", "WW...WDWWWWWWWWWWWWWWWWW", "........................" },
	{ "g4", "WW...WDWWWWWWWWWWWWWWWWW", "........................" },
	{ "h4", "WW...WDDWWWWWWWWWWWWWWWW", "WWD.DDDDWWWWWDDDWWWWWWWW" },
	{ "g5", "WW......WWWWWWWWWWWWWWWW", "WWW.W...WWWWWWWWWWWWWWWW" },
	{ "h5", "WW...W..WWWWWWWWWWWWWWWW", "WWD.DW..WWWWWWWWWWWWWWWW" },
};

// 1 White wins, 0 draw, -1 Black wins, -2 not in the table (a pawn moved or was taken, king elsewhere)
inline int fine70_verdict(const std::string& fen) {
	const size_t end = fen.find(' ');
	std::string pawns;
	int white = -1, black = -1, square = 56; // a8, then rank by rank down
	for (size_t i = 0; i < end; i++) {
		const char c = fen[i];
		if (c == '/') { square -= 16; continue; }
		if (isdigit((unsigned char)c)) { square += c - '0'; continue; }
		if (c == 'K') white = square;
		else if (c == 'k') black = square;
		else pawns += c + std::to_string(square) + " ";
		square++;
	}
	if (pawns != "p43 p32 P35 p37 P24 P27 P29 " || black < 40) return -2;
	const std::string name{ (char)('a' + white % 8), (char)('1' + white / 8) };
	for (const Fine70Verdicts& v : FINE70_VERDICTS) {
		if (name != v.white_king) continue;
		const char c = (fen[end + 1] == 'w' ? v.white_to_move : v.black_to_move)[black - 40];
		return c == 'W' ? 1 : c == 'D' ? 0 : c == 'L' ? -1 : -2;
	}
	return -2;
}
