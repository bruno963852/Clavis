/**
 * Pilulas de status. Semantica FIXA do design system: verde = trancada,
 * ambar = destrancada, vermelho = alarme/erro, ardosia = offline; indigo so
 * para marca/acoes. Sempre ponto + rotulo (cor nunca sozinha).
 */

import type { ReactNode } from "react";

import { cx } from "../../lib/cx";
import { STATUS_LABEL, type DeviceStatus, type Tone } from "../../lib/format";

const TONE: Record<Tone, string> = {
  ok: "bg-ok-subtle text-ok",
  warn: "bg-warn-subtle text-warn",
  danger: "bg-danger-subtle text-danger",
  neutral: "bg-offline-subtle text-fg-muted",
  accent: "bg-accent-subtle text-accent-hover",
};

interface PillProps {
  tone: Tone;
  dot?: boolean;
  size?: "sm" | "md";
  className?: string;
  children: ReactNode;
}

export function Pill({ tone, dot = true, size = "sm", className, children }: PillProps) {
  return (
    <span
      className={cx(
        "inline-flex items-center gap-1.5 rounded-full font-semibold",
        size === "sm" ? "px-2.5 py-[3px] text-xs" : "px-3 py-1 text-sm",
        TONE[tone],
        className,
      )}
    >
      {dot && <span className="h-[7px] w-[7px] rounded-full bg-current" aria-hidden />}
      {children}
    </span>
  );
}

const STATUS_TONE: Record<DeviceStatus, Tone> = {
  locked: "ok",
  unlocked: "warn",
  offline: "neutral",
  unknown: "neutral",
};

export function StatusBadge({ status, size = "sm" }: { status: DeviceStatus; size?: "sm" | "md" }) {
  return (
    <Pill tone={STATUS_TONE[status]} size={size}>
      {STATUS_LABEL[status]}
    </Pill>
  );
}
