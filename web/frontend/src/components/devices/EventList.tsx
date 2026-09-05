/**
 * Lista de eventos (auditoria): hora em mono, rotulo em portugues, origem a
 * direita. Zebra sutil; erros/alarmes em vermelho. Nao esconde tipos novos.
 */

import type { LockEvent } from "../../api/types";
import { cx } from "../../lib/cx";
import { eventView, fmtFull, fmtWhen, originLabel, parseTs } from "../../lib/format";

export function EventList({ events, loading }: { events: LockEvent[] | undefined; loading?: boolean }) {
  if (loading && !events) {
    return <p className="py-6 text-center text-sm text-fg-subtle">Carregando eventos…</p>;
  }
  if (!events || events.length === 0) {
    return <p className="py-6 text-center text-sm text-fg-subtle">Nenhum evento registrado ainda.</p>;
  }
  return (
    <ul className="flex flex-col">
      {events.map((ev) => {
        const v = eventView(ev);
        const ts = parseTs(ev.ts);
        return (
          <li
            key={ev.id}
            className="flex items-center gap-4 rounded-sm px-3 py-2.5 even:bg-[color-mix(in_srgb,var(--clv-surface-3)_50%,transparent)]"
          >
            <time
              dateTime={ev.ts}
              title={ts ? fmtFull(ts) : undefined}
              className="w-[110px] shrink-0 font-mono text-xs text-fg-subtle"
            >
              {ts ? fmtWhen(ts) : "—"}
            </time>
            <div className="min-w-0 flex-1">
              <p
                className={cx(
                  "truncate text-sm",
                  v.tone === "danger" && "text-danger",
                  v.tone === "warn" && ev.tipo !== "DESTRANCADA" && "text-warn",
                )}
              >
                {v.label}
              </p>
              {v.extra && <p className="truncate font-mono text-xs text-fg-subtle">{v.extra}</p>}
            </div>
            <span className="shrink-0 text-sm text-fg-muted">{originLabel(ev.origem, ev.ator)}</span>
          </li>
        );
      })}
    </ul>
  );
}
