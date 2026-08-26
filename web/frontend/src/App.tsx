import { useState, type CSSProperties } from "react";

const API_URL = import.meta.env.VITE_API_URL ?? "";

type Status = "locked" | "unlocked" | "offline" | "alarm";

const STATUS: Record<Status, { label: string; color: string; bg: string }> = {
  locked: { label: "Trancada", color: "var(--clv-ok)", bg: "var(--clv-ok-subtle)" },
  unlocked: { label: "Destrancada", color: "var(--clv-warn)", bg: "var(--clv-warn-subtle)" },
  offline: { label: "Offline", color: "var(--clv-offline)", bg: "var(--clv-offline-subtle)" },
  alarm: { label: "Alarme", color: "var(--clv-danger)", bg: "var(--clv-danger-subtle)" },
};

function Badge({ status }: { status: Status }) {
  const s = STATUS[status];
  const st: CSSProperties = {
    display: "inline-flex", alignItems: "center", gap: 6,
    padding: "4px 10px", borderRadius: "var(--clv-radius-full)",
    background: s.bg, color: s.color,
    fontSize: "var(--clv-text-sm)", fontWeight: 600,
  };
  return (
    <span style={st}>
      <span style={{ width: 7, height: 7, borderRadius: "50%", background: s.color }} />
      {s.label}
    </span>
  );
}

function DeviceCard({ name, id, status }: { name: string; id: string; status: Status }) {
  const card: CSSProperties = {
    background: "var(--clv-surface-2)", border: "1px solid var(--clv-border)",
    borderRadius: "var(--clv-radius-lg)", padding: "var(--clv-space-5)",
    display: "flex", flexDirection: "column", gap: "var(--clv-space-3)",
  };
  return (
    <div style={card}>
      <div style={{ display: "flex", justifyContent: "space-between", alignItems: "center" }}>
        <strong style={{ fontSize: "var(--clv-text-lg)" }}>{name}</strong>
        <Badge status={status} />
      </div>
      <span style={{ fontFamily: "var(--clv-font-mono)", fontSize: "var(--clv-text-xs)", color: "var(--clv-text-subtle)" }}>
        {id}
      </span>
    </div>
  );
}

export default function App() {
  const [light, setLight] = useState(false);
  document.documentElement.dataset.theme = light ? "light" : "dark";

  const page: CSSProperties = {
    minHeight: "100vh", background: "var(--clv-bg)", color: "var(--clv-text)",
    fontFamily: "var(--clv-font-sans)", padding: "var(--clv-space-8)",
  };
  const btn: CSSProperties = {
    background: "var(--clv-accent)", color: "var(--clv-accent-fg)", border: "none",
    borderRadius: "var(--clv-radius-md)", padding: "8px 14px",
    fontWeight: 600, cursor: "pointer",
  };

  return (
    <main style={page}>
      <header style={{ display: "flex", justifyContent: "space-between", alignItems: "center", marginBottom: "var(--clv-space-8)" }}>
        <div style={{ display: "flex", alignItems: "center", gap: 10 }}>
          <span style={{ width: 12, height: 12, borderRadius: 3, background: "var(--clv-accent)", boxShadow: "var(--clv-glow-accent)" }} />
          <h1 style={{ fontSize: "var(--clv-text-2xl)", margin: 0, letterSpacing: "-0.02em" }}>Clavis</h1>
        </div>
        <button style={btn} onClick={() => setLight((v) => !v)}>
          Tema: {light ? "claro" : "escuro"}
        </button>
      </header>

      <div style={{ display: "grid", gap: "var(--clv-space-4)", gridTemplateColumns: "repeat(auto-fill, minmax(220px, 1fr))" }}>
        <DeviceCard name="Portão" id="clv-a1b2c3" status="locked" />
        <DeviceCard name="Sala" id="clv-d4e5f6" status="unlocked" />
        <DeviceCard name="Garagem" id="clv-9a8b7c" status="offline" />
        <DeviceCard name="Depósito" id="clv-1122ee" status="alarm" />
      </div>

      <p style={{ marginTop: "var(--clv-space-8)", color: "var(--clv-text-muted)", fontSize: "var(--clv-text-sm)" }}>
        Esqueleto usando os tokens do design system. API: {API_URL || "(defina VITE_API_URL)"}
      </p>
    </main>
  );
}
