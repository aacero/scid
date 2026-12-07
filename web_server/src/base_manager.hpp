#pragma once

#include "config.hpp"
#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <string>
#include <unordered_map>
#include <vector>

class PBook;
struct scidBaseT;

namespace scidweb {

struct HeaderSearchQuery {
	std::string player;
	std::string white;
	std::string black;
	std::string event;
	std::string site;
	std::string round;
	std::string dateMin;
	std::string dateMax;
	int eloMin = 0;
	int eloMax = 0;
	int weloMin = 0;
	int weloMax = 0;
	int beloMin = 0;
	int beloMax = 0;
	std::string ecoMin;
	std::string ecoMax;
	std::string result; // subset of "10=*"
	std::string flags;
	std::string filterOp = "RESET"; // RESET | AND | OR
};

class BaseManager {
public:
	explicit BaseManager(const ServerConfig& config);
	~BaseManager();

	bool ecoLoaded() const;
	size_t openBaseCount() const;

	std::vector<CatalogDbEntry> catalog() const;

	/// Open a database (read-only) by relative catalog ID, or return existing handle.
	nlohmann::json openBase(const std::string& relId, std::string& errorOut,
	                        int& httpStatus);

	bool closeBase(int baseId, std::string& errorOut);

	nlohmann::json listOpenBases();

	/// Return windowed game list rows using SortCache + listGames.
	nlohmann::json listGames(int baseId, const std::string& filterId,
	                         const std::string& sortCriteria, size_t start,
	                         size_t count, std::string& errorOut,
	                         int& httpStatus);

	/// Decode a single 1-based game number to JSON tags, move tree, and PGN.
	nlohmann::json getGame(int baseId, uint32_t gameNum, std::string& errorOut,
	                       int& httpStatus);

	/// Run SCID header search (`search_index`) on a session-scoped filter.
	nlohmann::json searchHeader(int baseId, const std::string& sessionId,
	                            const HeaderSearchQuery& query,
	                            std::string& errorOut, int& httpStatus);

	/// Reset a session's header filter to include all games.
	nlohmann::json resetFilter(int baseId, const std::string& sessionId,
	                           std::string& errorOut, int& httpStatus);

	/// Query Opening Tree statistics for `fen` with generation-based cancellation.
	nlohmann::json queryTree(int baseId, const std::string& fen,
	                         const std::string& sessionId, uint64_t reqId,
	                         const std::string& headerFilterId,
	                         const std::string& sortBy, bool applyToFilter,
	                         std::string& errorOut, int& httpStatus);

	/// Look up ECO code and opening name for any FEN.
	nlohmann::json lookupEco(const std::string& fen, std::string& errorOut) const;

private:
	struct ManagedBase {
		int id = 0;
		CatalogDbEntry meta;
		std::unique_ptr<scidBaseT> base;
		std::mutex mu;
		std::deque<std::string> cachedSorts; // LRU of non-natural SortCaches (max 2)
		std::unordered_map<std::string, std::string> sessionHeaderFilters;
		std::unordered_map<std::string, std::string> sessionTreeFilters;
	};

	std::shared_ptr<ManagedBase> getBase(int baseId);
	std::shared_ptr<std::atomic<uint64_t>>
	getTreeGen(const std::string& sessionId, int baseId);

	ServerConfig config_;
	std::unique_ptr<PBook> ecoBook_;

	mutable std::mutex poolMu_;
	int nextBaseId_ = 1;
	std::unordered_map<int, std::shared_ptr<ManagedBase>> bases_;
	std::unordered_map<std::string, int> pathToBaseId_;

	std::mutex genMu_;
	std::unordered_map<std::string, std::shared_ptr<std::atomic<uint64_t>>> treeGens_;
};

} // namespace scidweb
