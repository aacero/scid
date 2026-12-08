import { useEffect, useRef } from "react";
import type { GameTree, TreeMoveNode } from "../chess/tree";
import { PaneDragHandle } from "./DockWorkspace";

interface NotationPaneProps {
  tree: GameTree;
  currentNodeId: string;
  onSelectNode: (id: string) => void;
}

function renderMoveNumber(ply: number, forceBlackDots: boolean): string | null {
  if (ply <= 0) return null;
  const fullMove = Math.floor((ply + 1) / 2);
  const isWhite = ply % 2 === 1;
  if (isWhite) return `${fullMove}.`;
  if (forceBlackDots) return `${fullMove}...`;
  return null;
}

export function NotationPane({
  tree,
  currentNodeId,
  onSelectNode,
}: NotationPaneProps) {
  const activeRef = useRef<HTMLButtonElement | null>(null);

  useEffect(() => {
    activeRef.current?.scrollIntoView({ block: "nearest", inline: "nearest" });
  }, [currentNodeId]);

  const root = tree.nodes[tree.rootId];
  const tags = tree.tags;
  const hasGame = Boolean(tags.White || tags.Black || tree.gameNum);

  function renderLine(startId: string, isVariation: boolean): React.ReactNode[] {
    const items: React.ReactNode[] = [];
    let curId: string | undefined = startId;
    let forceDots = true;

    while (curId) {
      const node: TreeMoveNode | undefined = tree.nodes[curId];
      if (!node) break;
      const parent = node.parentId ? tree.nodes[node.parentId] : null;
      const numLabel = renderMoveNumber(node.ply, forceDots);
      const isActive = node.id === currentNodeId;

      items.push(
        <span key={node.id}>
          {node.preComment && (
            <span className="move-comment">{node.preComment}</span>
          )}
          {numLabel && <span className="move-num">{numLabel}</span>}
          <button
            ref={isActive ? activeRef : undefined}
            type="button"
            className={`move-btn ${isActive ? "active" : ""} ${node.isLocal ? "local" : ""}`}
            onClick={() => onSelectNode(node.id)}
          >
            {node.san}
          </button>
          {node.nags.length > 0 && (
            <span className="nag-badge">{node.nags.join("")}</span>
          )}
          {node.comment && <span className="move-comment">{node.comment}</span>}
        </span>
      );

      // Render sibling variations right after the mainline move they branch from
      if (parent && parent.children[0] === node.id && parent.children.length > 1) {
        for (let i = 1; i < parent.children.length; i++) {
          const varStartId = parent.children[i];
          items.push(
            <span key={`var_${varStartId}`} className="variation-block">
              ({renderLine(varStartId, true)})
            </span>
          );
        }
        forceDots = true;
      } else {
        forceDots = Boolean(node.comment);
      }

      curId = node.children[0];
      if (isVariation && !curId) break;
    }

    return items;
  }

  return (
    <section
      className="pane pane-contained notation-pane"
      aria-label="Game Notation"
    >
      <div className="pane-header">
        <div className="pane-title-group">
          <PaneDragHandle paneId="notation" />
          <span className="pane-title">
            Notation {tree.gameNum ? `· Game #${tree.gameNum}` : ""}
          </span>
        </div>
        {tags.Result && <span className="badge num">{tags.Result}</span>}
      </div>

      {hasGame && (
        <div className="game-banner">
          <strong>{tags.White || "?"}</strong>
          {tags.WhiteElo ? ` (${tags.WhiteElo})` : ""} vs{" "}
          <strong>{tags.Black || "?"}</strong>
          {tags.BlackElo ? ` (${tags.BlackElo})` : ""}
          {" · "}
          <span>
            {[tags.Event, tags.Site, tags.Date].filter(Boolean).join(", ")}
          </span>
        </div>
      )}

      <div className="notation-scroll">
        {root?.comment && <div className="move-comment">{root.comment}</div>}
        {root && root.children.length > 0 ? (
          <>
            {renderLine(root.children[0], false)}
            {root.children.slice(1).map((cid) => (
              <span key={`rootvar_${cid}`} className="variation-block">
                ({renderLine(cid, true)})
              </span>
            ))}
          </>
        ) : (
          <div className="empty-state">
            No moves yet. Select a game below, drag pieces on the board, or
            click a move in the Opening Tree / Book.
          </div>
        )}
      </div>
    </section>
  );
}
