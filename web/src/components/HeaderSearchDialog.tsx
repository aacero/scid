import { useEffect, useRef, useState } from "react";
import type { HeaderSearchParams } from "../api/types";

interface HeaderSearchDialogProps {
  open: boolean;
  onClose: () => void;
  onSubmit: (params: HeaderSearchParams) => Promise<void>;
  onReset: () => Promise<void>;
}

export function HeaderSearchDialog({
  open,
  onClose,
  onSubmit,
  onReset,
}: HeaderSearchDialogProps) {
  const ref = useRef<HTMLDialogElement | null>(null);
  const [player, setPlayer] = useState("");
  const [white, setWhite] = useState("");
  const [black, setBlack] = useState("");
  const [event, setEvent] = useState("");
  const [site, setSite] = useState("");
  const [dateMin, setDateMin] = useState("");
  const [dateMax, setDateMax] = useState("");
  const [eloMin, setEloMin] = useState("");
  const [eloMax, setEloMax] = useState("");
  const [ecoMin, setEcoMin] = useState("");
  const [ecoMax, setEcoMax] = useState("");
  const [result, setResult] = useState("");
  const [flags, setFlags] = useState("");
  const [filterOp, setFilterOp] = useState<"RESET" | "AND" | "OR">("RESET");
  const [busy, setBusy] = useState(false);
  const [err, setErr] = useState("");

  useEffect(() => {
    const dlg = ref.current;
    if (!dlg) return;
    if (open && !dlg.open) {
      setErr("");
      dlg.showModal();
    } else if (!open && dlg.open) {
      dlg.close();
    }
  }, [open]);

  const handleSubmit = async (e: React.FormEvent) => {
    e.preventDefault();
    setBusy(true);
    setErr("");
    try {
      await onSubmit({
        player: player.trim() || undefined,
        white: white.trim() || undefined,
        black: black.trim() || undefined,
        event: event.trim() || undefined,
        site: site.trim() || undefined,
        dateMin: dateMin.trim() || undefined,
        dateMax: dateMax.trim() || undefined,
        eloMin: eloMin ? Number(eloMin) : undefined,
        eloMax: eloMax ? Number(eloMax) : undefined,
        ecoMin: ecoMin.trim().toUpperCase() || undefined,
        ecoMax: ecoMax.trim().toUpperCase() || undefined,
        result: result || undefined,
        flags: flags.trim() || undefined,
        filterOp,
      });
      onClose();
    } catch (ex) {
      setErr(ex instanceof Error ? ex.message : String(ex));
    } finally {
      setBusy(false);
    }
  };

  return (
    <dialog
      ref={ref}
      className="modal"
      onCancel={(e) => {
        e.preventDefault();
        onClose();
      }}
    >
      <div className="modal-header">
        <h2>Header Search (SCID Index)</h2>
        <button type="button" className="btn btn-icon" onClick={onClose}>
          ×
        </button>
      </div>

      <form onSubmit={handleSubmit}>
        <div className="modal-body">
          {err && (
            <div style={{ color: "var(--danger)", marginBlockEnd: 10 }}>
              {err}
            </div>
          )}

          <div className="form-grid">
            <label className="field" style={{ gridColumn: "span 2" }}>
              Player (either color)
              <input
                value={player}
                onChange={(e) => setPlayer(e.target.value)}
                placeholder='e.g. Carlsen or "Carlsen, Magnus"'
              />
            </label>

            <label className="field">
              White
              <input
                value={white}
                onChange={(e) => setWhite(e.target.value)}
                placeholder="White player"
              />
            </label>
            <label className="field">
              Black
              <input
                value={black}
                onChange={(e) => setBlack(e.target.value)}
                placeholder="Black player"
              />
            </label>

            <label className="field">
              Event
              <input
                value={event}
                onChange={(e) => setEvent(e.target.value)}
                placeholder="Tournament / Event"
              />
            </label>
            <label className="field">
              Site
              <input
                value={site}
                onChange={(e) => setSite(e.target.value)}
                placeholder="City / Country"
              />
            </label>

            <label className="field">
              Elo Min
              <input
                type="number"
                value={eloMin}
                onChange={(e) => setEloMin(e.target.value)}
                placeholder="e.g. 2600"
              />
            </label>
            <label className="field">
              Elo Max
              <input
                type="number"
                value={eloMax}
                onChange={(e) => setEloMax(e.target.value)}
                placeholder="e.g. 2900"
              />
            </label>

            <label className="field">
              Date Min (YYYY.MM.DD)
              <input
                value={dateMin}
                onChange={(e) => setDateMin(e.target.value)}
                placeholder="2020.01.01"
              />
            </label>
            <label className="field">
              Date Max (YYYY.MM.DD)
              <input
                value={dateMax}
                onChange={(e) => setDateMax(e.target.value)}
                placeholder="2026.12.31"
              />
            </label>

            <label className="field">
              ECO Min
              <input
                value={ecoMin}
                onChange={(e) => setEcoMin(e.target.value)}
                placeholder="B90"
              />
            </label>
            <label className="field">
              ECO Max
              <input
                value={ecoMax}
                onChange={(e) => setEcoMax(e.target.value)}
                placeholder="B99"
              />
            </label>

            <label className="field">
              Result
              <select
                value={result}
                onChange={(e) => setResult(e.target.value)}
              >
                <option value="">Any result</option>
                <option value="1">1-0 (White wins)</option>
                <option value="0">0-1 (Black wins)</option>
                <option value="=">1/2-1/2 (Draw)</option>
                <option value="10">Decisive (1-0 or 0-1)</option>
              </select>
            </label>

            <label className="field">
              SCID Flags / Filter Operation
              <div style={{ display: "flex", gap: 6 }}>
                <input
                  style={{ flex: 1 }}
                  value={flags}
                  onChange={(e) => setFlags(e.target.value)}
                  placeholder="e.g. W, B, T"
                />
                <select
                  value={filterOp}
                  onChange={(e) =>
                    setFilterOp(e.target.value as "RESET" | "AND" | "OR")
                  }
                >
                  <option value="RESET">New</option>
                  <option value="AND">AND</option>
                  <option value="OR">OR</option>
                </select>
              </div>
            </label>
          </div>
        </div>

        <div className="modal-footer">
          <button
            type="button"
            className="btn"
            onClick={async () => {
              await onReset();
              onClose();
            }}
          >
            Reset Filter
          </button>
          <button type="button" className="btn" onClick={onClose}>
            Cancel
          </button>
          <button type="submit" className="btn btn-primary" disabled={busy}>
            {busy ? "Searching…" : "Search"}
          </button>
        </div>
      </form>
    </dialog>
  );
}
