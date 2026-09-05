/**
 * Card de tranca do dashboard: nome + badge de status, id e "visto" em mono,
 * sinal Wi-Fi e a acao rapida (Abrir se trancada, Trancar se destrancada). O
 * card inteiro leva ao detalhe (link com overlay), o botao fica por cima.
 */

import { Wifi, WifiOff } from "lucide-react";
import { Link } from "react-router-dom";

import type { Device } from "../../api/types";
import { cx } from "../../lib/cx";
import { deviceStatus, fmtRssi, fmtWhen, parseTs } from "../../lib/format";
import { StatusBadge } from "../ui/Badge";
import { Button } from "../ui/Button";
import { useLockAction } from "./useLockAction";

export function DeviceCard({ device }: { device: Device }) {
  const status = deviceStatus(device);
  const { run, pending, sending } = useLockAction(device);
  const seen = parseTs(device.last_seen_at);
  const offline = status === "offline";

  const action = status === "locked" ? "unlock" : "lock";
  const actionLabel = pending
    ? "aguardando…"
    : status === "locked"
      ? "Abrir"
      : status === "unlocked"
        ? "Trancar"
        : "Abrir";

  return (
    <article
      className={cx(
        "relative flex flex-col gap-3.5 rounded-lg border border-border bg-surface-2 p-5 clv-transition hover:border-border-strong",
        offline && "opacity-75",
      )}
    >
      <div className="flex items-center justify-between gap-3">
        <Link
          to={`/trancas/${device.id}`}
          className="truncate text-base font-semibold after:absolute after:inset-0 after:rounded-lg after:content-['']"
        >
          {device.name}
        </Link>
        <StatusBadge status={status} />
      </div>

      <div className="flex flex-col gap-1 font-mono text-xs text-fg-subtle">
        <span className="truncate">{device.device_id}</span>
        <span>
          {seen
            ? offline
              ? `visto pela última vez ${fmtWhen(seen)}`
              : `atualizado ${fmtWhen(seen)}`
            : "nunca conectou"}
        </span>
      </div>

      <div className="flex items-center gap-2">
        {offline ? (
          <WifiOff className="h-4 w-4 text-offline" aria-hidden />
        ) : (
          <Wifi className="h-4 w-4 text-fg-muted" aria-hidden />
        )}
        <span className={cx("font-mono text-xs", offline ? "text-offline" : "text-fg-muted")}>
          {offline ? "sem conexão" : fmtRssi(device.rssi)}
        </span>
        <div className="flex-1" />
        <Button
          variant="secondary"
          size="sm"
          className="relative z-10"
          disabled={offline || status === "unknown"}
          loading={sending || pending !== null}
          onClick={() => run(action)}
          aria-label={`${actionLabel} ${device.name}`}
        >
          {actionLabel}
        </Button>
      </div>
    </article>
  );
}
