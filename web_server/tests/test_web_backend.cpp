#include "base_manager.hpp"
#include "book_manager.hpp"
#include "config.hpp"
#include "game_json.hpp"
#include "uci_manager.hpp"

#include "game.h"
#include "scidbase.h"
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>

namespace fs = std::filesystem;

namespace {

fs::path makeTempDir(const std::string& suffix) {
	fs::path p = fs::temp_directory_path() / ("scid_web_test_" + suffix);
	std::error_code ec;
	fs::remove_all(p, ec);
	fs::create_directories(p);
	return p;
}

} // namespace

TEST(ConfigSecurity, RejectsPathTraversal) {
	auto dir = makeTempDir("traversal");
	std::ofstream(dir / "sample.pgn") << "[Event \"Test\"]\n\n1. e4 e5 *\n";

	std::vector<fs::path> roots = {dir};
	EXPECT_TRUE(scidweb::resolveWithinRoots("sample.pgn", roots).has_value());
	EXPECT_FALSE(scidweb::resolveWithinRoots("../etc/passwd", roots).has_value());
	EXPECT_FALSE(scidweb::resolveWithinRoots("/etc/passwd", roots).has_value());
	EXPECT_FALSE(scidweb::resolveWithinRoots("sub/../../etc/passwd", roots).has_value());

	fs::remove_all(dir);
}

TEST(UciParser, ParsesCpMateAndMultiPvNormalizedToWhite) {
	const std::string startFen =
	    "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
	const std::string blackMoveFen =
	    "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq - 0 1";

	// White to move: +32 cp stays +32
	auto w = scidweb::parseUciInfoLine(
	    "info depth 20 seldepth 28 multipv 1 score cp 32 nodes 123456 nps 500000 time 240 pv e2e4 e7e5 g1f3",
	    startFen);
	ASSERT_TRUE(w.has_value());
	EXPECT_EQ(w->depth, 20);
	EXPECT_EQ(w->multipv, 1);
	ASSERT_TRUE(w->scoreCp.has_value());
	EXPECT_EQ(*w->scoreCp, 32);
	ASSERT_EQ(w->pvSan.size(), 3u);
	EXPECT_EQ(w->pvSan[0], "e4");
	EXPECT_EQ(w->pvSan[1], "e5");
	EXPECT_EQ(w->pvSan[2], "Nf3");

	// Black to move: engine reports +150 cp (good for Black) -> -150 White POV
	auto b = scidweb::parseUciInfoLine(
	    "info depth 18 multipv 2 score cp 150 lowerbound pv c7c5 g1f3",
	    blackMoveFen);
	ASSERT_TRUE(b.has_value());
	ASSERT_TRUE(b->scoreCp.has_value());
	EXPECT_EQ(*b->scoreCp, -150);
	EXPECT_EQ(b->bound, "lowerbound");
	ASSERT_EQ(b->pvSan.size(), 2u);
	EXPECT_EQ(b->pvSan[0], "c5");
	EXPECT_EQ(b->pvSan[1], "Nf3");

	// Black to move: mate 3 for Black -> -3 White POV
	auto m = scidweb::parseUciInfoLine(
	    "info depth 12 multipv 1 score mate 3 pv c7c5", blackMoveFen);
	ASSERT_TRUE(m.has_value());
	ASSERT_TRUE(m->scoreMate.has_value());
	EXPECT_EQ(*m->scoreMate, -3);
}

TEST(BaseManagerAndTree, OpenSearchTreeAndGameJsonRoundTrip) {
	auto dir = makeTempDir("pgn_roundtrip");
	{
		std::ofstream pgn(dir / "mini.pgn");
		pgn << "[Event \"Test Open\"]\n"
		    << "[Site \"Jacksonville\"]\n"
		    << "[Date \"2026.12.05\"]\n"
		    << "[Round \"1\"]\n"
		    << "[White \"Carlsen, Magnus\"]\n"
		    << "[Black \"Nakamura, Hikaru\"]\n"
		    << "[Result \"1-0\"]\n"
		    << "[WhiteElo \"2830\"]\n"
		    << "[BlackElo \"2802\"]\n"
		    << "[ECO \"C50\"]\n\n"
		    << "1. e4 e5 {Solid reply} 2. Nf3 Nc6 (2... Nf6 {Petroff}) 3. Bc4! Bc5 1-0\n\n"
		    << "[Event \"Test Open\"]\n"
		    << "[Site \"Jacksonville\"]\n"
		    << "[Date \"2026.12.05\"]\n"
		    << "[Round \"2\"]\n"
		    << "[White \"Anand, Viswanathan\"]\n"
		    << "[Black \"Carlsen, Magnus\"]\n"
		    << "[Result \"0-1\"]\n"
		    << "[WhiteElo \"2750\"]\n"
		    << "[BlackElo \"2830\"]\n"
		    << "[ECO \"B20\"]\n\n"
		    << "1. e4 c5 2. Nf3 d6 0-1\n";
	}

	scidweb::ServerConfig cfg;
	cfg.dbDirs = {dir};
	cfg.ecoFile = fs::path(SCID_REPO_DIR) / "scid.eco";

	scidweb::BaseManager mgr(cfg);
	EXPECT_TRUE(mgr.ecoLoaded());

	std::string err;
	int status = 0;
	auto opened = mgr.openBase("mini.pgn", err, status);
	ASSERT_FALSE(opened.is_null()) << err;
	EXPECT_EQ(status, 200);
	EXPECT_EQ(opened["numGames"], 2);
	int baseId = opened["baseId"];

	// Opening tree from start position
	auto tree = mgr.queryTree(
	    baseId, "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
	    "sess1", 1, "", "frequency", false, err, status);
	ASSERT_FALSE(tree.is_null()) << err;
	EXPECT_EQ(tree["totalGames"], 2);
	ASSERT_EQ(tree["moves"].size(), 1u);
	EXPECT_EQ(tree["moves"][0]["san"], "e4");
	EXPECT_EQ(tree["moves"][0]["uci"], "e2e4");
	EXPECT_EQ(tree["moves"][0]["count"], 2);

	// Header search for White = Carlsen
	scidweb::HeaderSearchQuery q;
	q.white = "Carlsen";
	auto searched = mgr.searchHeader(baseId, "sess1", q, err, status);
	ASSERT_FALSE(searched.is_null()) << err;
	EXPECT_EQ(searched["matched"], 1);

	// List games with header filter
	auto list = mgr.listGames(baseId, searched["filterId"], "N+", 0, 10, err, status);
	ASSERT_FALSE(list.is_null()) << err;
	ASSERT_EQ(list["games"].size(), 1u);
	EXPECT_EQ(list["games"][0]["white"], "Carlsen, Magnus");

	// Decode game 1 and verify variation, comment, and NAG serialization
	auto g1 = mgr.getGame(baseId, 1, err, status);
	ASSERT_FALSE(g1.is_null()) << err;
	EXPECT_EQ(g1["tags"]["White"], "Carlsen, Magnus");
	ASSERT_GE(g1["moves"].size(), 6u);
	EXPECT_EQ(g1["moves"][1]["san"], "e5");
	EXPECT_EQ(g1["moves"][1]["comment"], "Solid reply");
	// Move 4 (index 3, 2...Nc6) should have variation 2...Nf6
	ASSERT_TRUE(g1["moves"][3].contains("variations"));
	ASSERT_EQ(g1["moves"][3]["variations"].size(), 1u);
	EXPECT_EQ(g1["moves"][3]["variations"][0][0]["san"], "Nf6");
	EXPECT_EQ(g1["moves"][3]["variations"][0][0]["comment"], "Petroff");
	// Move 5 (index 4, 3.Bc4!) should have "!" NAG
	ASSERT_FALSE(g1["moves"][4]["nags"].empty());
	EXPECT_EQ(g1["moves"][4]["nags"][0], "!");

	fs::remove_all(dir);
}

TEST(BookManager, QueriesBundledPolyglotBook) {
	fs::path booksDir = fs::path(SCID_REPO_DIR) / "books";
	ASSERT_TRUE(fs::is_directory(booksDir));

	scidweb::BookManager bm({booksDir});
	auto cat = bm.catalog();
	ASSERT_FALSE(cat.empty());

	std::string err;
	auto res = bm.queryMoves(
	    "gm2600.bin",
	    "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", err);
	ASSERT_FALSE(res.is_null()) << err;
	ASSERT_FALSE(res["moves"].empty());
	// Top GM moves from starting position should have valid SAN and UCI
	EXPECT_FALSE(res["moves"][0]["san"].get<std::string>().empty());
	EXPECT_EQ(res["moves"][0]["uci"].get<std::string>().size(), 4u);
}
