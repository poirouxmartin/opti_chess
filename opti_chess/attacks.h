#pragma once

// Precomputed attack tables and classical-ray slider attacks, shared by move generation
// (movegen.cpp) and the evaluation attack maps (EvalControls). Square index = row * 8 + col,
// row 0 = rank 1.

#include "board.h"

#include <bit>
#include <cstdint>
#include <intrin.h>

namespace attacks {

	struct AttackTables {
		uint64_t knight[64];
		uint64_t king[64];
		uint64_t pawn[2][64];	// [0]: squares a white pawn on sq captures, [1]: same for a black pawn
		uint64_t ray[8][64];	// empty-board rays, in all_directions order (0-3 diagonal, 4-7 straight)
		uint64_t lines[64];		// union of the 8 rays (every square a queen on an empty board reaches)
		uint64_t diag_lines[64];	// union of the 4 diagonal rays
		uint64_t rect_lines[64];	// union of the 4 straight rays
		uint64_t zone1[64];		// squares at Chebyshev distance <= 1 of sq, sq included
		uint64_t zone2[64];		// squares at Chebyshev distance <= 2 of sq, sq included
		uint64_t rows_above[8];	// squares on rows strictly above the given row
		uint64_t rows_below[8];	// squares on rows strictly below the given row
	};

	constexpr AttackTables make_attack_tables() {
		AttackTables t{};
		for (int sq = 0; sq < 64; sq++) {
			const int r = sq >> 3, c = sq & 7;
			auto set = [](uint64_t& bb, int rr, int cc) { if (rr >= 0 && rr < 8 && cc >= 0 && cc < 8) bb |= 1ULL << (rr * 8 + cc); };
			for (int k = 0; k < 8; k++)
				set(t.knight[sq], r + knight_directions[k][0], c + knight_directions[k][1]);
			for (int d = 0; d < 8; d++) {
				const int dr = all_directions[d][0], dc = all_directions[d][1];
				set(t.king[sq], r + dr, c + dc);
				for (int rr = r + dr, cc = c + dc; rr >= 0 && rr < 8 && cc >= 0 && cc < 8; rr += dr, cc += dc)
					t.ray[d][sq] |= 1ULL << (rr * 8 + cc);
				t.lines[sq] |= t.ray[d][sq];
				(d < 4 ? t.diag_lines[sq] : t.rect_lines[sq]) |= t.ray[d][sq];
			}
			set(t.pawn[0][sq], r + 1, c - 1);
			set(t.pawn[0][sq], r + 1, c + 1);
			set(t.pawn[1][sq], r - 1, c - 1);
			set(t.pawn[1][sq], r - 1, c + 1);
			for (int dr = -2; dr <= 2; dr++)
				for (int dc = -2; dc <= 2; dc++) {
					set(t.zone2[sq], r + dr, c + dc);
					if (dr >= -1 && dr <= 1 && dc >= -1 && dc <= 1)
						set(t.zone1[sq], r + dr, c + dc);
				}
		}
		for (int r = 0; r < 8; r++)
			for (int rr = 0; rr < 8; rr++) {
				if (rr > r) t.rows_above[r] |= 0xFFULL << (rr * 8);
				if (rr < r) t.rows_below[r] |= 0xFFULL << (rr * 8);
			}
		return t;
	}

	inline constexpr AttackTables ATTACKS = make_attack_tables();

	// Squares reached along one ray, stopping on (and including) the first blocker. Branch-free, one
	// table read: the ray is cut by a mask of the squares up to the nearest blocker (no blocker: the
	// mask holds the whole ray).
	inline uint64_t ray_attacks(const int d, const int sq, const uint64_t occ) noexcept {
		const uint64_t ray = ATTACKS.ray[d][sq];
		const uint64_t blockers = ray & occ;
		// Directions 2, 3, 6, 7 increase the square index: nearest blocker = lowest bit
		if ((d & 2) != 0)
			return ray & (blockers ^ (blockers - 1));
		unsigned long nearest;
		_BitScanReverse64(&nearest, blockers | 1);
		return ray & (~0ULL << nearest);
	}

	inline uint64_t diag_attacks(const int sq, const uint64_t occ) noexcept {
		return ray_attacks(0, sq, occ) | ray_attacks(1, sq, occ) | ray_attacks(2, sq, occ) | ray_attacks(3, sq, occ);
	}

	inline uint64_t rect_attacks(const int sq, const uint64_t occ) noexcept {
		return ray_attacks(4, sq, occ) | ray_attacks(5, sq, occ) | ray_attacks(6, sq, occ) | ray_attacks(7, sq, occ);
	}
}
