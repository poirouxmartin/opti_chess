#pragma once

// Every string of the GUI panel, English and French. English is the default; OPTI_LANG=fr selects
// French (docs/ENVIRONMENT.md). A new entry needs both columns (test Ui.EveryTextHasBothLanguages).
#include <cstdlib>

enum class Txt {
	play, analysis, position, settings,
	players, white, black, human, minutes, game, new_game, reset_clock, puzzle, start_clock, stop_clock,
	best_move, evaluation, depth, draw, arrows, clear, promote, details, back, analyze, stop, play_best, no_analysis,
	clipboard, paste_fen, copy_fen, copy_pgn, files, save, load, screenshot, other, chesscom,
	search, graph, main_table, forced, off, boost, site_link, follow_board, auto_play, window, full_screen, flip,
	score, nodes, table,
	material, placement, activity, tactics, pawns, king, endgame, nature, static_eval, report,
	bot_waits, fen_copied, pgn_copied, bad_fen, saved, save_failed, no_file, no_board, shot_saved, no_move,
	count
};

struct UiString { const char* en; const char* fr; };

inline constexpr UiString UI_STRINGS[] = {
	{ "Play", "Jouer" }, { "Analysis", "Analyse" }, { "Position", "Position" }, { "Settings", "Réglages" },
	{ "Players", "Joueurs" }, { "White", "Blancs" }, { "Black", "Noirs" }, { "Human", "Humain" },
	{ "Minutes", "Minutes" }, { "Game", "Partie" }, { "New game", "Nouvelle partie" }, { "Reset clock", "Réinitialiser" },
	{ "Puzzle", "Problème" }, { "Start clock", "Lancer la pendule" }, { "Stop clock", "Arrêter la pendule" },
	{ "best move", "meilleur coup" }, { "evaluation", "évaluation" }, { "depth", "profondeur" }, { "Draw", "Nulle" },
	{ "Arrows", "Flèches" }, { "Clear", "Effacer" }, { "Promote", "Promouvoir" }, { "Details", "Détails" }, { "Back", "Retour" },
	{ "Analyze", "Analyser" }, { "Stop", "Arrêter" }, { "Play best", "Jouer le meilleur" }, { "No analysis yet", "Aucune analyse" },
	{ "Clipboard", "Presse-papiers" }, { "Paste FEN", "Coller FEN" }, { "Copy FEN", "Copier FEN" }, { "Copy PGN", "Copier PGN" },
	{ "Files", "Fichiers" }, { "Save", "Enregistrer" }, { "Load", "Charger" }, { "Screenshot", "Capture" },
	{ "Other", "Autre" }, { "chess.com", "chess.com" },
	{ "Search", "Recherche" }, { "Transposition graph", "Graphe de transpositions" }, { "Main table", "Table principale" },
	{ "Forced", "Forcé" }, { "Off", "Non" }, { "Boost", "Priorité haute" }, { "Site link", "Lien site" },
	{ "Follow board", "Suivre un échiquier" }, { "Auto-play", "Jeu automatique" }, { "Window", "Fenêtre" },
	{ "Full screen", "Plein écran" }, { "Flip", "Tourner" },
	{ "score", "score" }, { "nodes", "nœuds" }, { "Table", "Tableau" },
	{ "Material", "Matériel" }, { "Placement", "Placement" }, { "Activity", "Activité" }, { "Tactics", "Tactique" }, { "Pawns", "Pions" },
	{ "King", "Roi" }, { "Endgame", "Finale" }, { "Nature", "Nature" }, { "Static evaluation", "Éval. statique" }, { "Report", "Rapport" },
	{ "Bot waits: start clock", "Bot en attente : lancer la pendule" }, { "FEN copied", "FEN copiée" }, { "PGN copied", "PGN copié" },
	{ "Invalid position", "Position invalide" }, { "Position saved", "Position enregistrée" }, { "Save failed", "Échec enregistrement" },
	{ "No saved position", "Aucune position" }, { "No board on screen", "Aucun échiquier visible" },
	{ "Screenshot saved", "Capture enregistrée" }, { "Analyze first", "Analyser d'abord" },
};
static_assert(sizeof(UI_STRINGS) / sizeof(UI_STRINGS[0]) == (size_t)Txt::count, "one UiString per Txt");

inline bool ui_french() {
	static const bool fr = [] { const char* e = getenv("OPTI_LANG"); return e != nullptr && (e[0] == 'f' || e[0] == 'F'); }();
	return fr;
}

inline const char* tr(const Txt t) {
	const UiString& s = UI_STRINGS[(int)t];
	return ui_french() ? s.fr : s.en;
}
