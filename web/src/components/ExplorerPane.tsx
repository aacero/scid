import { useMemo, useState } from "react";
import type {
  BookMovesResponse,
  CatalogBook,
  TreeResponse,
} from "../api/types";
import { PaneDragHandle } from "./DockWorkspace";

interface ExplorerPaneProps {
  activeTab: "tree" | "book";
  onChangeTab: (tab: "tree" | "book") => void;
  tree: TreeResponse | null;
  treeLoading: boolean;
  treeSort: "frequency" | "score" | "alpha";
  onChangeTreeSort: (sort: "frequency" | "score" | "alpha") => void;
  filterByPosition: boolean;
  onToggleFilterByPosition: () => void;
  hasActiveBase: boolean;
  books: CatalogBook[];
  selectedBook: string;
  onSelectBook: (bookId: string) => void;
  bookMoves: BookMovesResponse | null;
  bookLoading: boolean;
  onPlayMove: (uci: string) => void;
}

export function ExplorerPane({
  activeTab,
  onChangeTab,
  tree,
  treeLoading,
  treeSort,
  onChangeTreeSort,
  filterByPosition,
  onToggleFilterByPosition,
  hasActiveBase,
  books,
  selectedBook,
  onSelectBook,
  bookMoves,
  bookLoading,
  onPlayMove,
}: ExplorerPaneProps) {
  const [bookSearch, setBookSearch] = useState("");

  const filteredBooks = useMemo(() => {
    const q = bookSearch.trim().toLowerCase();
    if (!q) return books.slice(0, 120);
    return books
      .filter(
        (b) =>
          b.name.toLowerCase().includes(q) ||
          b.id.toLowerCase().includes(q) ||
          b.category.toLowerCase().includes(q)
      )
      .slice(0, 120);
  }, [books, bookSearch]);

  const moves = tree?.moves ?? [];

  return (
    <section
      className="pane pane-contained explorer-pane"
      aria-label="Opening Explorer"
    >
      <div className="pane-header">
        <div className="pane-title-group">
          <PaneDragHandle paneId="explorer" />
          <div className="tab-strip" role="tablist">
          <button
            type="button"
            role="tab"
            aria-selected={activeTab === "tree"}
            className={`tab-btn ${activeTab === "tree" ? "active" : ""}`}
            onClick={() => onChangeTab("tree")}
          >
            Opening Tree
          </button>
          <button
            type="button"
            role="tab"
            aria-selected={activeTab === "book"}
            className={`tab-btn ${activeTab === "book" ? "active" : ""}`}
            onClick={() => onChangeTab("book")}
          >
            Polyglot Book
          </button>
          </div>
        </div>

        {activeTab === "tree" && (
          <div className="engine-controls">
            <select
              aria-label="Tree sort order"
              value={treeSort}
              onChange={(e) =>
                onChangeTreeSort(
                  e.target.value as "frequency" | "score" | "alpha"
                )
              }
            >
              <option value="frequency">Sort: Freq</option>
              <option value="score">Sort: Score</option>
              <option value="alpha">Sort: Alpha</option>
            </select>
            <button
              type="button"
              className={`btn ${filterByPosition ? "btn-active" : ""}`}
              onClick={onToggleFilterByPosition}
              disabled={!hasActiveBase}
              title="Restrict bottom Game List to games reaching current board position"
            >
              {filterByPosition ? "Filtered by Pos" : "Filter Games"}
            </button>
          </div>
        )}
      </div>

      {activeTab === "tree" ? (
        <>
          <div className="explorer-toolbar">
            <span className="num">
              {treeLoading
                ? "Scanning position…"
                : tree && !tree.cancelled
                  ? `${(tree.totalGames ?? 0).toLocaleString()} games`
                  : "Open a database to view tree"}
            </span>
            {tree && !tree.cancelled && tree.elapsedMs !== undefined && (
              <span className="badge num">
                {tree.elapsedMs} ms{tree.cached ? " · cached" : ""}
              </span>
            )}
          </div>

          <div className="explorer-scroll">
            {!hasActiveBase ? (
              <div className="empty-state">
                Open a database (+ Open DB) to explore the Opening Tree.
              </div>
            ) : moves.length === 0 && !treeLoading ? (
              <div className="empty-state">
                No games in this database reach this position.
              </div>
            ) : (
              <table className="data-table">
                <thead>
                  <tr>
                    <th>Move</th>
                    <th>Games</th>
                    <th>W / D / B</th>
                    <th>Score</th>
                    <th className="col-hide-narrow">Elo</th>
                    <th className="col-hide-narrow">Perf</th>
                    <th className="col-hide-narrow">Year</th>
                    <th className="col-hide-narrow">ECO</th>
                  </tr>
                </thead>
                <tbody>
                  {moves.map((m) => {
                    const totalRes =
                      m.whiteWins + m.draws + m.blackWins || m.count || 1;
                    const wPct = (100 * m.whiteWins) / totalRes;
                    const dPct = (100 * m.draws) / totalRes;
                    const bPct = Math.max(0, 100 - wPct - dPct);
                    return (
                      <tr
                        key={m.san}
                        onClick={() => {
                          if (m.uci) onPlayMove(m.uci);
                        }}
                        title={
                          m.uci
                            ? `Play ${m.san} (${m.count.toLocaleString()} games)`
                            : "Game ends here"
                        }
                      >
                        <td className="num" style={{ fontWeight: 700 }}>
                          {m.san}
                        </td>
                        <td className="num">
                          {m.count.toLocaleString()}{" "}
                          <span style={{ color: "var(--text-muted)" }}>
                            ({m.pct.toFixed(1)}%)
                          </span>
                        </td>
                        <td>
                          <div
                            className="wdl-bar"
                            title={`White ${wPct.toFixed(1)}% · Draw ${dPct.toFixed(1)}% · Black ${bPct.toFixed(1)}%`}
                          >
                            <div
                              className="wdl-w"
                              style={{ inlineSize: `${wPct}%` }}
                            />
                            <div
                              className="wdl-d"
                              style={{ inlineSize: `${dPct}%` }}
                            />
                            <div
                              className="wdl-b"
                              style={{ inlineSize: `${bPct}%` }}
                            />
                          </div>
                        </td>
                        <td className="num">{m.scoreWhite.toFixed(1)}%</td>
                        <td className="num col-hide-narrow">
                          {m.avgElo || "–"}
                        </td>
                        <td className="num col-hide-narrow">
                          {m.perfElo || "–"}
                        </td>
                        <td className="num col-hide-narrow">
                          {m.avgYear || "–"}
                        </td>
                        <td
                          className="num col-hide-narrow"
                          style={{ color: "var(--accent)" }}
                        >
                          {m.eco}
                        </td>
                      </tr>
                    );
                  })}
                </tbody>
              </table>
            )}
          </div>
        </>
      ) : (
        <>
          <div className="explorer-toolbar">
            <input
              type="search"
              className="quick-input"
              style={{ inlineSize: 130 }}
              placeholder="Filter books…"
              value={bookSearch}
              onChange={(e) => setBookSearch(e.target.value)}
            />
            <select
              aria-label="Select Polyglot book"
              style={{
                flex: "1 1 160px",
                padding: "3px 6px",
                borderRadius: "var(--radius-sm)",
                border: "1px solid var(--border)",
                background: "var(--bg-surface)",
                fontSize: 12.5,
              }}
              value={selectedBook}
              onChange={(e) => onSelectBook(e.target.value)}
            >
              {books.length === 0 && <option value="">No .bin books found</option>}
              {filteredBooks.map((b) => (
                <option key={b.id} value={b.id}>
                  {b.category === "top" ? b.name : `${b.category}/${b.name}`}
                </option>
              ))}
            </select>
          </div>

          <div className="explorer-scroll">
            {bookLoading ? (
              <div className="empty-state">Loading book moves…</div>
            ) : !bookMoves || bookMoves.moves.length === 0 ? (
              <div className="empty-state">
                Position not found in {selectedBook || "selected book"}.
              </div>
            ) : (
              <table className="data-table">
                <thead>
                  <tr>
                    <th>Move</th>
                    <th>Weight</th>
                    <th>Distribution</th>
                    <th>Score</th>
                    <th>Depth</th>
                  </tr>
                </thead>
                <tbody>
                  {bookMoves.moves.map((m) => (
                    <tr
                      key={`${m.san}_${m.uci}`}
                      onClick={() => {
                        if (m.uci) onPlayMove(m.uci);
                      }}
                    >
                      <td className="num" style={{ fontWeight: 700 }}>
                        {m.san}
                      </td>
                      <td className="num">{m.pct.toFixed(0)}%</td>
                      <td>
                        <div className="wdl-bar" style={{ inlineSize: 100 }}>
                          <div
                            style={{
                              inlineSize: `${Math.min(100, Math.max(2, m.pct))}%`,
                              background: "var(--accent)",
                            }}
                          />
                        </div>
                      </td>
                      <td className="num">
                        {m.score !== undefined
                          ? `${m.score >= 0 ? "+" : ""}${(m.score / 100).toFixed(2)}`
                          : "–"}
                      </td>
                      <td className="num">{m.depth ?? "–"}</td>
                    </tr>
                  ))}
                </tbody>
              </table>
            )}
          </div>
        </>
      )}
    </section>
  );
}
