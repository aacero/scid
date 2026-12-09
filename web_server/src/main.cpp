#include "base_manager.hpp"
#include "book_manager.hpp"
#include "config.hpp"
#include "routes.hpp"
#include "uci_manager.hpp"

#include <atomic>
#include <csignal>
#include <filesystem>
#include <httplib.h>
#include <iostream>
#include <sstream>

namespace {

httplib::Server* g_server = nullptr;
scidweb::UciManager* g_uci = nullptr;

void handleSignal(int) {
	if (g_uci) g_uci->shutdown();
	if (g_server) g_server->stop();
}

void splitCsv(const std::string& s, std::vector<std::string>& out) {
	std::istringstream iss(s);
	std::string item;
	while (std::getline(iss, item, ',')) {
		if (!item.empty()) out.push_back(item);
	}
}

void printUsage(const char* prog) {
	std::cout << "Usage: " << prog << " [options]\n"
	          << "  --host <addr>           Bind address (default 127.0.0.1)\n"
	          << "  --port <port>           Listen port (default 8780)\n"
	          << "  --db-dir <dir>          Allowed database root directory (repeatable)\n"
	          << "  --book-dir <dir>        Allowed Polyglot .bin book directory (repeatable)\n"
	          << "  --eco-file <path>       Path to scid.eco\n"
	          << "  --engines-config <path> Path to engines.json\n"
	          << "  --static-dir <dir>      Path to built web/dist frontend directory\n"
	          << "  --autoload <id1,id2>    Comma-separated database IDs to open at startup\n"
	          << "  --tree-cache <n>        TreeCache position slots per DB (default 1000)\n"
	          << "  --read-only             Force all databases to open read-only\n"
	          << "  --help                  Show this help\n";
}

} // namespace

int main(int argc, char* argv[]) {
	std::signal(SIGPIPE, SIG_IGN);

	scidweb::ServerConfig cfg;
	for (int i = 1; i < argc; ++i) {
		std::string arg = argv[i];
		auto needVal = [&](const char* name) -> std::string {
			if (i + 1 >= argc) {
				std::cerr << "Missing value for " << name << "\n";
				std::exit(2);
			}
			return argv[++i];
		};

		if (arg == "--host") {
			cfg.host = needVal("--host");
		} else if (arg == "--port") {
			cfg.port = std::stoi(needVal("--port"));
		} else if (arg == "--db-dir") {
			cfg.dbDirs.emplace_back(needVal("--db-dir"));
		} else if (arg == "--book-dir") {
			cfg.bookDirs.emplace_back(needVal("--book-dir"));
		} else if (arg == "--eco-file") {
			cfg.ecoFile = needVal("--eco-file");
		} else if (arg == "--engines-config") {
			cfg.enginesConfig = needVal("--engines-config");
		} else if (arg == "--static-dir") {
			cfg.staticDir = needVal("--static-dir");
		} else if (arg == "--autoload") {
			splitCsv(needVal("--autoload"), cfg.autoload);
		} else if (arg == "--tree-cache") {
			cfg.treeCacheSize = static_cast<size_t>(std::stoull(needVal("--tree-cache")));
		} else if (arg == "--read-only") {
			cfg.readOnly = true;
		} else if (arg == "--help" || arg == "-h") {
			printUsage(argv[0]);
			return 0;
		} else {
			std::cerr << "Unknown option: " << arg << "\n";
			printUsage(argv[0]);
			return 2;
		}
	}

	scidweb::BaseManager bases(cfg);
	scidweb::BookManager books(cfg.bookDirs);
	scidweb::UciManager uci(scidweb::loadEngines(cfg.enginesConfig));

	for (const auto& dbId : cfg.autoload) {
		std::string err;
		int status = 0;
		auto res = bases.openBase(dbId, err, status);
		if (res.is_null()) {
			std::cerr << "[scid-web] autoload warning (" << dbId << "): " << err << "\n";
		} else {
			std::cout << "[scid-web] autoloaded " << dbId << " ("
			          << res.value("numGames", 0) << " games in "
			          << res.value("openMs", 0) << " ms)\n";
		}
	}

	httplib::Server server;
	server.new_task_queue = [] { return new httplib::ThreadPool(16); };

	// Security headers
	server.set_default_headers({
	    {"X-Content-Type-Options", "nosniff"},
	    {"Referrer-Policy", "same-origin"},
	});

	scidweb::registerRoutes(server, bases, books, uci);

	if (!cfg.staticDir.empty() && std::filesystem::is_directory(cfg.staticDir)) {
		server.set_mount_point("/", cfg.staticDir.string());
		std::cout << "[scid-web] serving static frontend from " << cfg.staticDir << "\n";
	}

	g_server = &server;
	g_uci = &uci;
	std::signal(SIGINT, handleSignal);
	std::signal(SIGTERM, handleSignal);

	std::cout << "[scid-web] listening on http://" << cfg.host << ":" << cfg.port
	          << " (eco=" << (bases.ecoLoaded() ? "loaded" : "none")
	          << ", engines=" << uci.listEngines().size() << ")\n"
	          << std::flush;

	if (!server.listen(cfg.host, cfg.port)) {
		std::cerr << "[scid-web] failed to bind " << cfg.host << ":" << cfg.port << "\n";
		return 1;
	}

	uci.shutdown();
	return 0;
}
