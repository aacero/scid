#include "base_manager.hpp"

#include "game.h"
#include "game_json.hpp"
#include "pbook.h"
#include "position.h"
#include "scidbase.h"
#include "searchpos.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

// Defined in src/searchindex.cpp (declared without pulling in tkscid.h / tcl.h)
errorT search_index(const scidBaseT* base, HFilter& filter, int argc,
                    const char** argv, const Progress& progress);

namespace scidweb {

namespace {

std::pair<std::string, std::string> splitEcoStr(std::string_view ecoStr) {
	if (ecoStr.empty()) return {"", ""};
	size_t sp = ecoStr.find(' ');
	if (sp == std::string_view::npos) {
		return {std::string(ecoStr), ""};
	}
	std::string code(ecoStr.substr(0, sp));
	std::string_view name = ecoStr.substr(sp + 1);
	if (name.size() >= 2 && name.front() == '"' && name.back() == '"') {
		name = name.substr(1, name.size() - 2);
	}
	return {std::move(code), std::string(name)};
}

std::string fullMoveToUci(const Position& pos, FullMove m) {
	if (!m || m.isNull()) return "";
	simpleMoveT sm;
	if (m.isCastle()) {
		auto side = m.getTo() > m.getFrom() ? KING : QUEEN;
		pos.makeMove(m.getFrom(), m.getFrom(), side, sm);
	} else {
		auto promo = m.isPromo() ? m.getPromo() : INVALID_PIECE;
		pos.makeMove(m.getFrom(), m.getTo(), promo, sm);
	}
	return simpleMoveToUci(pos, sm);
}

bool isValidSortCriteria(const std::string& crit) {
	if (crit.empty() || crit.size() > 30 || (crit.size() % 2) != 0) return false;
	static const std::string validFields = "dyesnwborRmDEWBVCA150iNc";
	for (size_t i = 0; i < crit.size(); i += 2) {
		if (validFields.find(crit[i]) == std::string::npos) return false;
		if (crit[i + 1] != '+' && crit[i + 1] != '-') return false;
	}
	return true;
}

std::string sanitizeSession(const std::string& s) {
	return s.empty() ? "default" : s;
}

class CancelProgress : public Progress::Impl {
public:
	CancelProgress(std::shared_ptr<std::atomic<uint64_t>> gen, uint64_t expected)
	    : gen_(std::move(gen)), expected_(expected) {}

	bool report(size_t, size_t, const char*) override {
		return gen_->load(std::memory_order_relaxed) == expected_;
	}

private:
	std::shared_ptr<std::atomic<uint64_t>> gen_;
	uint64_t expected_;
};

nlohmann::json baseSummaryJson(const CatalogDbEntry& meta, int id,
                               const scidBaseT& base) {
	std::string description;
	std::string dbType;
	for (const auto& [k, v] : base.getExtraInfo()) {
		if (std::strcmp(k, "description") == 0) description = v;
		if (std::strcmp(k, "type") == 0) dbType = v;
	}
	return nlohmann::json{
	    {"baseId", id},
	    {"id", meta.id},
	    {"name", meta.name},
	    {"codec", meta.codec},
	    {"sizeBytes", meta.sizeBytes},
	    {"numGames", base.numGames()},
	    {"readOnly", base.isReadOnly()},
	    {"description", description},
	    {"type", dbType},
	};
}

} // namespace

BaseManager::BaseManager(const ServerConfig& config) : config_(config) {
	if (!config_.ecoFile.empty()) {
		auto [err, pb] = PBook::ReadEcoFile(config_.ecoFile.c_str());
		if (err == OK && pb) {
			ecoBook_ = std::move(pb);
		}
	}
}

BaseManager::~BaseManager() {
	std::lock_guard<std::mutex> lock(poolMu_);
	for (auto& [id, mb] : bases_) {
		std::lock_guard<std::mutex> bLock(mb->mu);
		if (mb->base && mb->base->inUse) {
			mb->base->Close();
		}
	}
	bases_.clear();
}

bool BaseManager::ecoLoaded() const { return ecoBook_ != nullptr; }

size_t BaseManager::openBaseCount() const {
	std::lock_guard<std::mutex> lock(poolMu_);
	return bases_.size();
}

std::vector<CatalogDbEntry> BaseManager::catalog() const {
	return scanDatabases(config_.dbDirs);
}

std::shared_ptr<BaseManager::ManagedBase> BaseManager::getBase(int baseId) {
	std::lock_guard<std::mutex> lock(poolMu_);
	auto it = bases_.find(baseId);
	return (it == bases_.end()) ? nullptr : it->second;
}

std::shared_ptr<std::atomic<uint64_t>>
BaseManager::getTreeGen(const std::string& sessionId, int baseId) {
	std::string key = sanitizeSession(sessionId) + "#" + std::to_string(baseId);
	std::lock_guard<std::mutex> lock(genMu_);
	auto& ptr = treeGens_[key];
	if (!ptr) {
		ptr = std::make_shared<std::atomic<uint64_t>>(0);
	}
	return ptr;
}

nlohmann::json BaseManager::openBase(const std::string& relId,
                                     std::string& errorOut, int& httpStatus) {
	auto entry = resolveDatabase(relId, config_.dbDirs);
	if (!entry) {
		httpStatus = 404;
		errorOut = "Database not found or outside allowed directories: " + relId;
		return nullptr;
	}

	// Return already-open base if canonical path matches
	{
		std::lock_guard<std::mutex> lock(poolMu_);
		auto it = pathToBaseId_.find(entry->fullPath);
		if (it != pathToBaseId_.end()) {
			auto mb = bases_[it->second];
			std::lock_guard<std::mutex> bLock(mb->mu);
			httpStatus = 200;
			return baseSummaryJson(mb->meta, mb->id, *mb->base);
		}
	}

	auto mb = std::make_shared<ManagedBase>();
	mb->meta = *entry;
	mb->base = std::make_unique<scidBaseT>();

	auto t0 = std::chrono::steady_clock::now();
	errorT err = mb->base->open(entry->codec, FMODE_ReadOnly,
	                            entry->fullPath.c_str());
	if (err != OK && err != ERROR_NameDataLoss) {
		httpStatus = 500;
		errorOut = "Failed to open database (SCID error " + std::to_string(err) + ")";
		return nullptr;
	}
	mb->base->treeCache.CacheResize(config_.treeCacheSize);
	auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
	                     std::chrono::steady_clock::now() - t0)
	                     .count();

	int assignedId = 0;
	{
		std::lock_guard<std::mutex> lock(poolMu_);
		// Re-check race if two requests opened same DB concurrently
		auto it = pathToBaseId_.find(entry->fullPath);
		if (it != pathToBaseId_.end()) {
			mb->base->Close();
			auto existing = bases_[it->second];
			std::lock_guard<std::mutex> bLock(existing->mu);
			httpStatus = 200;
			return baseSummaryJson(existing->meta, existing->id, *existing->base);
		}
		assignedId = nextBaseId_++;
		mb->id = assignedId;
		pathToBaseId_[entry->fullPath] = assignedId;
		bases_[assignedId] = mb;
	}

	auto res = baseSummaryJson(mb->meta, assignedId, *mb->base);
	res["openMs"] = elapsedMs;
	httpStatus = 200;
	return res;
}

bool BaseManager::closeBase(int baseId, std::string& errorOut) {
	std::shared_ptr<ManagedBase> mb;
	{
		std::lock_guard<std::mutex> lock(poolMu_);
		auto it = bases_.find(baseId);
		if (it == bases_.end()) {
			errorOut = "Base not found";
			return false;
		}
		mb = it->second;
		pathToBaseId_.erase(mb->meta.fullPath);
		bases_.erase(it);
	}
	std::lock_guard<std::mutex> bLock(mb->mu);
	if (mb->base && mb->base->inUse) {
		mb->base->Close();
	}
	return true;
}

nlohmann::json BaseManager::listOpenBases() {
	std::vector<std::shared_ptr<ManagedBase>> snapshot;
	{
		std::lock_guard<std::mutex> lock(poolMu_);
		for (const auto& [id, mb] : bases_) {
			snapshot.push_back(mb);
		}
	}
	std::sort(snapshot.begin(), snapshot.end(),
	          [](const auto& a, const auto& b) { return a->id < b->id; });

	nlohmann::json arr = nlohmann::json::array();
	for (const auto& mb : snapshot) {
		std::lock_guard<std::mutex> bLock(mb->mu);
		arr.push_back(baseSummaryJson(mb->meta, mb->id, *mb->base));
	}
	return arr;
}

nlohmann::json BaseManager::listGames(int baseId, const std::string& filterId,
                                      const std::string& sortCriteria,
                                      size_t start, size_t count,
                                      std::string& errorOut, int& httpStatus) {
	auto mb = getBase(baseId);
	if (!mb) {
		httpStatus = 404;
		errorOut = "Base not found";
		return nullptr;
	}

	std::string crit = sortCriteria.empty() ? "N+" : sortCriteria;
	if (!isValidSortCriteria(crit)) {
		httpStatus = 400;
		errorOut = "Invalid sort criteria: " + crit;
		return nullptr;
	}
	count = std::min<size_t>(count, 500);

	std::lock_guard<std::mutex> lock(mb->mu);
	std::string fid = filterId.empty() ? "dbfilter" : filterId;
	HFilter filter = mb->base->getFilter(fid);
	if (filter == nullptr) {
		filter = mb->base->getFilter("dbfilter");
		fid = "dbfilter";
	}

	size_t totalMatched = filter->size();

	// Maintain at most 2 non-natural SortCaches per base to bound RAM on 13M+ DBs
	if (crit != "N+" && crit != "N-") {
		auto it = std::find(mb->cachedSorts.begin(), mb->cachedSorts.end(), crit);
		if (it == mb->cachedSorts.end()) {
			while (mb->cachedSorts.size() >= 2) {
				mb->base->releaseSortCache(mb->cachedSorts.front().c_str());
				mb->cachedSorts.pop_front();
			}
			if (mb->base->createSortCache(crit.c_str())) {
				mb->cachedSorts.push_back(crit);
			}
		}
	}

	std::vector<gamenumT> ids(count);
	size_t returned = 0;
	if (start < totalMatched && count > 0) {
		if (crit == "N+" && totalMatched == mb->base->numGames()) {
			returned = std::min(count, totalMatched - start);
			for (size_t i = 0; i < returned; ++i) {
				ids[i] = static_cast<gamenumT>(start + i);
			}
		} else if (crit == "N-" && totalMatched == mb->base->numGames()) {
			returned = std::min(count, totalMatched - start);
			for (size_t i = 0; i < returned; ++i) {
				ids[i] = static_cast<gamenumT>(totalMatched - 1 - (start + i));
			}
		} else {
			returned = mb->base->listGames(crit.c_str(), start, count, filter,
			                               ids.data());
		}
	}

	const NameBase* nb = mb->base->getNameBase();
	nlohmann::json rows = nlohmann::json::array();
	char dateBuf[32] = {};
	char ecoBuf[16] = {};
	char flagBuf[32] = {};

	for (size_t i = 0; i < returned; ++i) {
		gamenumT gnum = ids[i];
		const IndexEntry* ie = mb->base->getIndexEntry(gnum);
		date_DecodeToString(ie->GetDate(), dateBuf);
		eco_ToExtendedString(ie->GetEcoCode(), ecoBuf);
		std::memset(flagBuf, 0, sizeof(flagBuf));
		ie->GetFlagStr(flagBuf, "WBMENPTKQ!?U123456");

		rows.push_back({
		    {"gameNum", gnum + 1},
		    {"white", nb->GetName(NAME_PLAYER, ie->GetWhite())},
		    {"black", nb->GetName(NAME_PLAYER, ie->GetBlack())},
		    {"whiteElo", ie->GetWhiteElo()},
		    {"blackElo", ie->GetBlackElo()},
		    {"result", RESULT_LONGSTR[ie->GetResult()]},
		    {"date", std::string(dateBuf)},
		    {"eco", std::string(ecoBuf)},
		    {"plyCount", ie->GetNumHalfMoves()},
		    {"event", nb->GetName(NAME_EVENT, ie->GetEvent())},
		    {"site", nb->GetName(NAME_SITE, ie->GetSite())},
		    {"round", nb->GetName(NAME_ROUND, ie->GetRound())},
		    {"flags", std::string(flagBuf)},
		    {"comments", ie->GetCommentCount()},
		    {"variations", ie->GetVariationCount()},
		    {"nags", ie->GetNagCount()},
		});
	}

	httpStatus = 200;
	return nlohmann::json{
	    {"baseId", baseId},
	    {"filterId", fid},
	    {"sort", crit},
	    {"start", start},
	    {"total", mb->base->numGames()},
	    {"matched", totalMatched},
	    {"games", std::move(rows)},
	};
}

nlohmann::json BaseManager::getGame(int baseId, uint32_t gameNum,
                                    std::string& errorOut, int& httpStatus) {
	auto mb = getBase(baseId);
	if (!mb) {
		httpStatus = 404;
		errorOut = "Base not found";
		return nullptr;
	}

	std::lock_guard<std::mutex> lock(mb->mu);
	if (gameNum == 0 || gameNum > mb->base->numGames()) {
		httpStatus = 404;
		errorOut = "Game number out of range";
		return nullptr;
	}

	const IndexEntry* ie = mb->base->getIndexEntry(gameNum - 1);
	Game game;
	errorT err = mb->base->getGame(*ie, game);
	if (err != OK) {
		httpStatus = 500;
		errorOut = "Failed to decode game (SCID error " + std::to_string(err) + ")";
		return nullptr;
	}

	auto res = serializeGame(game, ecoBook_.get());
	res["baseId"] = baseId;
	res["gameNum"] = gameNum;
	httpStatus = 200;
	return res;
}

nlohmann::json BaseManager::searchHeader(int baseId,
                                         const std::string& sessionId,
                                         const HeaderSearchQuery& q,
                                         std::string& errorOut,
                                         int& httpStatus) {
	auto mb = getBase(baseId);
	if (!mb) {
		httpStatus = 404;
		errorOut = "Base not found";
		return nullptr;
	}

	std::vector<std::string> args;
	auto addArg = [&](const std::string& flag, const std::string& val) {
		if (!val.empty()) {
			args.push_back(flag);
			args.push_back(val);
		}
	};

	addArg("-filter", q.filterOp.empty() ? "RESET" : q.filterOp);
	addArg("-player", q.player);
	addArg("-white", q.white);
	addArg("-black", q.black);
	addArg("-event", q.event);
	addArg("-site", q.site);
	addArg("-round", q.round);
	if (!q.dateMin.empty() || !q.dateMax.empty()) {
		std::string dMin = q.dateMin.empty() ? "0000.00.00" : q.dateMin;
		std::string dMax = q.dateMax.empty() ? "2099.12.31" : q.dateMax;
		addArg("-date", dMin + " " + dMax);
	}
	if (q.eloMin > 0 || q.eloMax > 0) {
		int lo = q.eloMin > 0 ? q.eloMin : 0;
		int hi = q.eloMax > 0 ? q.eloMax : 4000;
		addArg("-elo", std::to_string(lo) + " " + std::to_string(hi));
	}
	if (q.weloMin > 0 || q.weloMax > 0) {
		int lo = q.weloMin > 0 ? q.weloMin : 0;
		int hi = q.weloMax > 0 ? q.weloMax : 4000;
		addArg("-welo", std::to_string(lo) + " " + std::to_string(hi));
	}
	if (q.beloMin > 0 || q.beloMax > 0) {
		int lo = q.beloMin > 0 ? q.beloMin : 0;
		int hi = q.beloMax > 0 ? q.beloMax : 4000;
		addArg("-belo", std::to_string(lo) + " " + std::to_string(hi));
	}
	if (!q.ecoMin.empty() || !q.ecoMax.empty()) {
		std::string eMin = q.ecoMin.empty() ? "A00" : q.ecoMin;
		std::string eMax = q.ecoMax.empty() ? "E99z" : q.ecoMax;
		addArg("-eco", eMin + " " + eMax);
	}
	addArg("-result", q.result);
	addArg("-flag", q.flags);

	std::vector<const char*> argv;
	argv.reserve(args.size());
	for (const auto& s : args) argv.push_back(s.c_str());

	std::string sess = sanitizeSession(sessionId);
	std::lock_guard<std::mutex> lock(mb->mu);
	auto& fid = mb->sessionHeaderFilters[sess];
	if (fid.empty()) {
		fid = mb->base->newFilter();
	}
	HFilter filter = mb->base->getFilter(fid);

	auto t0 = std::chrono::steady_clock::now();
	errorT err = search_index(mb->base.get(), filter, static_cast<int>(argv.size()),
	                          argv.data(), Progress());
	auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
	                     std::chrono::steady_clock::now() - t0)
	                     .count();

	if (err != OK) {
		httpStatus = 500;
		errorOut = "Header search failed (SCID error " + std::to_string(err) + ")";
		return nullptr;
	}

	httpStatus = 200;
	return nlohmann::json{
	    {"baseId", baseId},
	    {"filterId", fid},
	    {"matched", filter->size()},
	    {"total", mb->base->numGames()},
	    {"elapsedMs", elapsedMs},
	};
}

nlohmann::json BaseManager::resetFilter(int baseId,
                                        const std::string& sessionId,
                                        std::string& errorOut,
                                        int& httpStatus) {
	auto mb = getBase(baseId);
	if (!mb) {
		httpStatus = 404;
		errorOut = "Base not found";
		return nullptr;
	}

	std::string sess = sanitizeSession(sessionId);
	std::lock_guard<std::mutex> lock(mb->mu);
	auto it = mb->sessionHeaderFilters.find(sess);
	if (it != mb->sessionHeaderFilters.end()) {
		HFilter f = mb->base->getFilter(it->second);
		if (f != nullptr) {
			f->includeAll();
		}
	}
	httpStatus = 200;
	return nlohmann::json{
	    {"baseId", baseId},
	    {"filterId", "dbfilter"},
	    {"matched", mb->base->numGames()},
	    {"total", mb->base->numGames()},
	};
}

nlohmann::json BaseManager::queryTree(int baseId, const std::string& fen,
                                      const std::string& sessionId,
                                      uint64_t reqId,
                                      const std::string& headerFilterId,
                                      const std::string& sortBy,
                                      bool applyToFilter, std::string& errorOut,
                                      int& httpStatus) {
	auto mb = getBase(baseId);
	if (!mb) {
		httpStatus = 404;
		errorOut = "Base not found";
		return nullptr;
	}

	Position pos;
	if (pos.ReadFromFEN(fen.c_str()) != OK) {
		httpStatus = 400;
		errorOut = "Invalid FEN";
		return nullptr;
	}

	std::string sess = sanitizeSession(sessionId);
	auto genPtr = getTreeGen(sess, baseId);
	uint64_t myGen = reqId ? reqId : (genPtr->fetch_add(1, std::memory_order_relaxed) + 1);
	// Always store the latest requested generation so older in-flight scans cancel
	uint64_t prev = genPtr->load(std::memory_order_relaxed);
	while (myGen > prev && !genPtr->compare_exchange_weak(prev, myGen, std::memory_order_relaxed)) {
	}
	if (myGen < prev) {
		httpStatus = 200;
		return nlohmann::json{{"cancelled", true}, {"reqId", myGen}};
	}

	auto t0 = std::chrono::steady_clock::now();
	std::lock_guard<std::mutex> lock(mb->mu);

	// Re-check after acquiring mutex in case a newer request superseded us while waiting
	if (genPtr->load(std::memory_order_relaxed) != myGen) {
		httpStatus = 200;
		return nlohmann::json{{"cancelled", true}, {"reqId", myGen}};
	}

	HFilter baseTreeFilter(mb->base->treeFilter);
	bool cached = mb->base->treeCache.cacheRestore(pos, *mb->base->treeFilter);
	if (!cached) {
		Progress progress(new CancelProgress(genPtr, myGen));
		SearchPos sp(pos);
		bool completed = sp.setFilter(*mb->base, baseTreeFilter, progress);
		if (!completed) {
			httpStatus = 200;
			return nlohmann::json{{"cancelled", true}, {"reqId", myGen}};
		}
		mb->base->treeCache.cacheAdd(pos, *mb->base->treeFilter);
	}

	// Compose with optional header filter: main=headerFilter, mask="tree" so
	// HFilter::get() returns the exact ply stored in treeFilter!
	std::string effectiveFilterId = "tree";
	if (!headerFilterId.empty() && headerFilterId != "dbfilter") {
		std::string composed = mb->base->composeFilter(headerFilterId, "tree");
		if (!composed.empty()) {
			effectiveFilterId = composed;
		}
	}
	HFilter effectiveFilter = mb->base->getFilter(effectiveFilterId);
	auto tree = mb->base->getTreeStat(effectiveFilter);

	std::string returnedFilterId;
	if (applyToFilter) {
		auto& sfid = mb->sessionTreeFilters[sess];
		if (sfid.empty()) {
			sfid = mb->base->newFilter();
		}
		HFilter snap = mb->base->getFilter(sfid);
		snap->clear();
		for (gamenumT g : effectiveFilter) {
			snap.set(g, effectiveFilter.get(g));
		}
		returnedFilterId = sfid;
	}

	if (sortBy == "score") {
		bool whiteToMove = (pos.GetToMove() == WHITE);
		std::sort(tree.begin(), tree.end(), [&](const auto& a, const auto& b) {
			return whiteToMove ? (a.score() > b.score()) : (a.score() < b.score());
		});
	} else if (sortBy == "alpha") {
		std::sort(tree.begin(), tree.end(), [](const auto& a, const auto& b) {
			std::string sa = a.move ? a.move.getSAN() : "[end]";
			std::string sb = b.move ? b.move.getSAN() : "[end]";
			return sa < sb;
		});
	}

	uint64_t totalGames = 0;
	for (const auto& node : tree) {
		totalGames += node.freq[0];
	}

	nlohmann::json movesJson = nlohmann::json::array();
	for (const auto& node : tree) {
		std::string san = node.move ? node.move.getSAN() : "[end]";
		std::string uci = fullMoveToUci(pos, node.move);

		std::string moveEco;
		if (ecoBook_ && node.move && !node.move.isNull()) {
			Position nextPos = pos;
			simpleMoveT sm;
			if (node.move.isCastle()) {
				auto side = node.move.getTo() > node.move.getFrom() ? KING : QUEEN;
				nextPos.makeMove(node.move.getFrom(), node.move.getFrom(), side, sm);
			} else {
				auto promo = node.move.isPromo() ? node.move.getPromo() : INVALID_PIECE;
				nextPos.makeMove(node.move.getFrom(), node.move.getTo(), promo, sm);
			}
			nextPos.DoSimpleMove(sm);
			auto [c, _] = splitEcoStr(ecoBook_->findECOstr(&nextPos));
			moveEco = std::move(c);
		}

		double pct = totalGames > 0 ? (100.0 * node.freq[0] / totalGames) : 0.0;
		movesJson.push_back({
		    {"san", san},
		    {"uci", uci},
		    {"count", node.freq[0]},
		    {"whiteWins", node.freq[RESULT_White]},
		    {"draws", node.freq[RESULT_Draw]},
		    {"blackWins", node.freq[RESULT_Black]},
		    {"pct", std::round(pct * 10.0) / 10.0},
		    {"scoreWhite", node.score() / 10.0},
		    {"drawPct", std::round(node.percDraws() * 10.0) / 10.0},
		    {"avgElo", static_cast<int>(std::lround(node.avgElo()))},
		    {"perfElo", static_cast<int>(std::lround(node.eloPerformance()))},
		    {"avgYear", static_cast<int>(std::lround(node.avgYear()))},
		    {"eco", moveEco},
		});
	}

	std::string posEco, posEcoName;
	if (ecoBook_) {
		Position tmp = pos;
		std::tie(posEco, posEcoName) = splitEcoStr(ecoBook_->findECOstr(&tmp));
	}

	auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
	                     std::chrono::steady_clock::now() - t0)
	                     .count();

	httpStatus = 200;
	return nlohmann::json{
	    {"baseId", baseId},
	    {"cancelled", false},
	    {"reqId", myGen},
	    {"cached", cached},
	    {"elapsedMs", elapsedMs},
	    {"totalGames", totalGames},
	    {"eco", posEco},
	    {"ecoName", posEcoName},
	    {"treeFilterId", returnedFilterId},
	    {"moves", std::move(movesJson)},
	};
}

nlohmann::json BaseManager::lookupEco(const std::string& fen,
                                      std::string& errorOut) const {
	Position pos;
	if (pos.ReadFromFEN(fen.c_str()) != OK) {
		errorOut = "Invalid FEN";
		return nullptr;
	}
	std::string code, name;
	if (ecoBook_) {
		std::tie(code, name) = splitEcoStr(ecoBook_->findECOstr(&pos));
	}
	return nlohmann::json{
	    {"eco", code},
	    {"name", name},
	};
}

} // namespace scidweb
