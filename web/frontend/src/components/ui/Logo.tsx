/** Marca Clavis (chave estilizada, tracos arredondados) - herda currentColor. */

import { cx } from "../../lib/cx";

export function LogoMark({ className }: { className?: string }) {
  return (
    <svg
      viewBox="0 0 144 256"
      className={className}
      fill="none"
      stroke="currentColor"
      strokeWidth="11"
      strokeLinecap="round"
      strokeLinejoin="round"
      aria-hidden
    >
      <circle cx="72" cy="64" r="48" />
      <path d="M 61.7 92.2 A 30 30 0 1 1 82.3 92.2" />
      <circle cx="72" cy="56" r="11" fill="currentColor" stroke="none" />
      <path d="M 72 67 L 72 112" />
      <path d="M 86 106 L 86 232 L 58 232 L 58 200 L 40 200 L 40 176 L 58 176 L 58 164 L 40 164 L 40 148 L 58 148 L 58 106" />
      <path d="M 97.5 135.6 A 20 20 0 0 1 97.5 168.4" />
      <path d="M 105.5 124.1 A 34 34 0 0 1 105.5 179.9" />
    </svg>
  );
}

export function Wordmark({ className }: { className?: string }) {
  return (
    <div className={cx("flex items-center gap-2.5", className)}>
      <LogoMark className="h-[30px] w-[17px] text-accent" />
      <span className="text-lg font-bold tracking-[0.03em]">Clavis</span>
    </div>
  );
}
