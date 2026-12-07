import { Chess } from "chessops/chess";
import { INITIAL_FEN, makeFen, parseFen } from "chessops/fen";
import { makeSan } from "chessops/san";
import { parseUci, makeSquare } from "chessops/util";
import { chessgroundDests } from "chessops/compat";
import type { Key } from "chessground/types";
import type { GameDetailResponse, RawMoveNode } from "../api/types";

export const START_FEN = INITIAL_FEN;

export interface TreeMoveNode {
  id: string;
  parentId: string | null;
  ply: number;
  san: string;
  uci: string;
  fen: string;
  nags: string[];
  comment: string;
  preComment?: string;
  children: string[];
  isLocal?: boolean;
}

export interface GameTree {
  rootId: string;
  nodes: Record<string, TreeMoveNode>;
  tags: Record<string, string>;
  baseId?: number;
  gameNum?: number;
  pgn: string;
}

export function createEmptyTree(startFen = START_FEN): GameTree {
  const rootId = "root";
  return {
    rootId,
    nodes: {
      [rootId]: {
        id: rootId,
        parentId: null,
        ply: 0,
        san: "",
        uci: "",
        fen: startFen,
        nags: [],
        comment: "",
        children: [],
      },
    },
    tags: {},
    pgn: "",
  };
}

export function buildGameTree(detail: GameDetailResponse): GameTree {
  const rootId = "root";
  const nodes: Record<string, TreeMoveNode> = {
    [rootId]: {
      id: rootId,
      parentId: null,
      ply: detail.initialPly || 0,
      san: "",
      uci: "",
      fen: detail.startFen || START_FEN,
      nags: [],
      comment: detail.rootComment || "",
      children: [],
    },
  };

  function insertLine(parentId: string, line: RawMoveNode[]) {
    let curParent = parentId;
    for (const raw of line) {
      const id = `n_${raw.id}`;
      const node: TreeMoveNode = {
        id,
        parentId: curParent,
        ply: raw.ply,
        san: raw.san,
        uci: raw.uci,
        fen: raw.fen,
        nags: raw.nags || [],
        comment: raw.comment || "",
        preComment: raw.preComment,
        children: [],
      };
      nodes[id] = node;
      nodes[curParent].children.push(id);

      // Alternative variations share curParent (they replace this move)
      if (raw.variations && raw.variations.length > 0) {
        for (const varLine of raw.variations) {
          insertLine(curParent, varLine);
        }
      }
      curParent = id;
    }
  }

  insertLine(rootId, detail.moves || []);

  return {
    rootId,
    nodes,
    tags: detail.tags || {},
    baseId: detail.baseId,
    gameNum: detail.gameNum,
    pgn: detail.pgn || "",
  };
}

export function playUciMove(
  tree: GameTree,
  currentNodeId: string,
  uci: string
): { tree: GameTree; nextNodeId: string } | null {
  const cur = tree.nodes[currentNodeId];
  if (!cur) return null;

  // Reuse existing child if move already exists at this branch
  const existingId = cur.children.find((cid) => tree.nodes[cid]?.uci === uci);
  if (existingId) {
    return { tree, nextNodeId: existingId };
  }

  const setup = parseFen(cur.fen);
  if (setup.isErr) return null;
  const pos = Chess.fromSetup(setup.value);
  if (pos.isErr) return null;

  const move = parseUci(uci);
  if (!move || !pos.value.isLegal(move)) return null;

  const san = makeSan(pos.value, move);
  pos.value.play(move);
  const nextFen = makeFen(pos.value.toSetup());

  const newId = `local_${Date.now()}_${Math.random().toString(36).slice(2, 7)}`;
  const nextNode: TreeMoveNode = {
    id: newId,
    parentId: currentNodeId,
    ply: cur.ply + 1,
    san,
    uci,
    fen: nextFen,
    nags: [],
    comment: "",
    children: [],
    isLocal: true,
  };

  const updatedParent: TreeMoveNode = {
    ...cur,
    children: [...cur.children, newId],
  };

  return {
    tree: {
      ...tree,
      nodes: {
        ...tree.nodes,
        [currentNodeId]: updatedParent,
        [newId]: nextNode,
      },
    },
    nextNodeId: newId,
  };
}

export function legalDestsForFen(fen: string): {
  dests: Map<Key, Key[]>;
  turnColor: "white" | "black";
  inCheck: boolean;
  kingSquare?: Key;
} {
  const setup = parseFen(fen);
  if (setup.isErr) {
    return { dests: new Map(), turnColor: "white", inCheck: false };
  }
  const pos = Chess.fromSetup(setup.value);
  if (pos.isErr) {
    return { dests: new Map(), turnColor: "white", inCheck: false };
  }
  const chess = pos.value;
  const dests = chessgroundDests(chess);
  const inCheck = chess.isCheck();
  const kSq = chess.board.kingOf(chess.turn);
  return {
    dests,
    turnColor: chess.turn,
    inCheck,
    kingSquare: kSq !== undefined ? (makeSquare(kSq) as Key) : undefined,
  };
}

export function uciToKeys(uci: string): [Key, Key] | undefined {
  if (!uci || uci.length < 4 || uci === "0000") return undefined;
  return [uci.slice(0, 2) as Key, uci.slice(2, 4) as Key];
}

export function getEndOfLine(tree: GameTree, startId: string): string {
  let id = startId;
  while (tree.nodes[id]?.children.length) {
    id = tree.nodes[id].children[0];
  }
  return id;
}

export function switchSiblingVariation(
  tree: GameTree,
  currentNodeId: string,
  delta: number
): string | null {
  const node = tree.nodes[currentNodeId];
  if (!node || !node.parentId) return null;
  const parent = tree.nodes[node.parentId];
  if (!parent || parent.children.length <= 1) return null;
  const idx = parent.children.indexOf(currentNodeId);
  if (idx === -1) return null;
  const nextIdx = (idx + delta + parent.children.length) % parent.children.length;
  return parent.children[nextIdx];
}
