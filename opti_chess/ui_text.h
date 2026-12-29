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
	tests, positions, iterations, check, check_all, add_position, expected, to_decide, known_failure, by_iterations, move, copy_report,
	report_copied, not_checked, no_stockfish, best, value, no_false_mate, near_stockfish, at_least, at_most, above, below, mate_in, mated_in, lichess,
	run_again, copy_result, solved, of, played, against, same_puzzles, per_puzzle, about, left, by_rating, up_to, over,
	to, missed, not_move, value_too_low, replay, replay_game, replay_hint_1, replay_hint_2, paste_pgn, board_game, values_by, pgn_stops,
	drops, no_drop, match, match_title, opponent, no_engine_1, no_engine_2, games, clock_each, both_colours, start_match,
	new_match, interrupted, won_drawn_lost, move_word, games_open, won, drawn, lost, with, moves, mate, on_time, illegal, too_long,
	job_running, bad_pgn, already_there, no_puzzles,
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
	{ "Tests", "Tests" }, { "Positions", "Positions" }, { "iterations", "itérations" }, { "Check", "Tester" },
	{ "Check all", "Tout tester" }, { "Add this position", "Ajouter la position" }, { "expected", "attendu" }, { "to decide", "à trancher" }, { "known failure", "échec connu" },
	{ "Evaluation by iterations", "Évaluation par itérations" }, { "Move", "Coup" }, { "Copy bug report", "Copier le rapport de bug" },
	{ "Report copied", "Rapport copié" }, { "not checked yet", "pas encore testé" }, { "Stockfish not found", "Stockfish introuvable" },
	{ "best", "meilleur" }, { "value", "valeur" }, { "no false mate shown", "aucun faux mat affiché" },
	{ "near Stockfish", "proche de Stockfish" }, { "at least", "au moins" }, { "at most", "au plus" }, { "above", "au-dessus de" }, { "below", "en dessous de" }, { "mate in", "mat en" }, { "mated in", "maté en" },
	{ "Lichess puzzles", "Puzzles Lichess" }, { "Run again", "Relancer" }, { "Copy result", "Copier le résultat" }, { "solved", "résolus" },
	{ "of", "sur" }, { "played", "joués" }, { "against", "contre" }, { "same puzzles", "mêmes puzzles" },
	{ "iterations per puzzle", "itérations par puzzle" }, { "about", "environ" }, { "left", "restant" },
	{ "Solved by rating", "Résolus par niveau" }, { "up to", "jusqu'à" }, { "over", "plus de" }, { "to", "à" },
	{ "Missed puzzles", "Puzzles ratés" }, { "not", "pas" }, { "value too low", "valeur trop basse" }, { "Replay", "Relire" }, { "Replay a game", "Relire une partie" },
	{ "Paste a PGN, or drop a .pgn file here:", "Coller un PGN, ou déposer un fichier .pgn :" },
	{ "the moves where the evaluation falls are listed.", "les coups où l'évaluation chute sont listés." }, { "Paste PGN", "Coller un PGN" },
	{ "Game on the board", "Partie de l'échiquier" }, { "Values:", "Valeurs :" },
	{ "Move that cannot be played:", "Coup impossible à jouer :" }, { "Evaluation drops", "Chutes de l'évaluation" },
	{ "None of 0.4 pawn or more.", "Aucune de 0,4 pion ou plus." }, { "Match", "Match" },
	{ "Match against an earlier version", "Match contre une ancienne version" }, { "Opponent", "Adversaire" },
	{ "No earlier version found", "Aucune ancienne version trouvée" },
	{ "Put their .exe files in a folder named \"engines\", beside this program.", "Mettre leurs fichiers .exe dans un dossier « engines », à côté du programme." },
	{ "Games", "Parties" }, { "Clock:", "Pendule :" },
	{ "25 openings, each with both colours", "25 ouvertures, chacune avec les deux couleurs" }, { "Start the match", "Lancer le match" },
	{ "New match", "Nouveau match" }, { "Match interrupted", "Match interrompu" }, { "won - drawn - lost", "gagnées - nulles - perdues" }, { "move", "coup" },
	{ "Games (click to open)", "Parties (cliquer pour ouvrir)" }, { "won", "gagnée" }, { "drawn", "nulle" }, { "lost", "perdue" },
	{ "with", "avec les" }, { "moves", "coups" }, { "checkmate", "mat" }, { "on time", "au temps" }, { "illegal move", "coup illégal" },
	{ "too long", "trop longue" }, { "Another test is running", "Un autre test est en cours" },
	{ "No game in this text", "Aucune partie dans ce texte" }, { "Already in the list", "Déjà dans la liste" },
	{ "Puzzle file not found", "Fichier de puzzles introuvable" },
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
