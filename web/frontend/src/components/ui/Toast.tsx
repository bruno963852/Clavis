/**
 * Toasts (canto inferior direito): sucesso/atencao/erro/info com borda esquerda
 * colorida + icone, auto-dismiss (mais tempo para erros). `useToast().push(...)`.
 */

import { Check, CircleAlert, Info, TriangleAlert, X } from "lucide-react";
import { createContext, useCallback, useContext, useMemo, useRef, useState, type ReactNode } from "react";

import { cx } from "../../lib/cx";
import type { Tone } from "../../lib/format";

export interface ToastInput {
  tone: Tone;
  title: string;
  description?: string;
}

interface ToastItem extends ToastInput {
  id: number;
}

interface ToastApi {
  push: (t: ToastInput) => void;
}

const ToastContext = createContext<ToastApi | null>(null);

const ICON: Record<Tone, ReactNode> = {
  ok: <Check className="h-[18px] w-[18px] text-ok" />,
  warn: <TriangleAlert className="h-[18px] w-[18px] text-warn" />,
  danger: <CircleAlert className="h-[18px] w-[18px] text-danger" />,
  neutral: <Info className="h-[18px] w-[18px] text-fg-muted" />,
  accent: <Info className="h-[18px] w-[18px] text-accent-hover" />,
};

const BORDER: Record<Tone, string> = {
  ok: "border-l-ok",
  warn: "border-l-warn",
  danger: "border-l-danger",
  neutral: "border-l-offline",
  accent: "border-l-accent",
};

export function ToastProvider({ children }: { children: ReactNode }) {
  const [items, setItems] = useState<ToastItem[]>([]);
  const seq = useRef(0);

  const remove = useCallback((id: number) => setItems((xs) => xs.filter((x) => x.id !== id)), []);

  const push = useCallback(
    (t: ToastInput) => {
      const id = ++seq.current;
      setItems((xs) => [...xs.slice(-4), { ...t, id }]);
      window.setTimeout(() => remove(id), t.tone === "danger" ? 7000 : 4500);
    },
    [remove],
  );

  const api = useMemo(() => ({ push }), [push]);

  return (
    <ToastContext.Provider value={api}>
      {children}
      <div
        className="pointer-events-none fixed bottom-4 right-4 z-50 flex w-[min(360px,calc(100vw-2rem))] flex-col gap-2"
        aria-live="polite"
      >
        {items.map((t) => (
          <div
            key={t.id}
            role="status"
            className={cx(
              "pointer-events-auto flex items-start gap-3 rounded-md border border-border border-l-4 bg-surface-2 p-3.5 shadow-2",
              BORDER[t.tone],
            )}
          >
            <span className="mt-0.5 shrink-0">{ICON[t.tone]}</span>
            <div className="min-w-0 flex-1">
              <p className="text-sm font-semibold">{t.title}</p>
              {t.description && <p className="mt-0.5 text-xs text-fg-muted">{t.description}</p>}
            </div>
            <button
              type="button"
              onClick={() => remove(t.id)}
              aria-label="Fechar aviso"
              className="rounded-sm p-0.5 text-fg-subtle hover:text-fg clv-transition"
            >
              <X className="h-4 w-4" />
            </button>
          </div>
        ))}
      </div>
    </ToastContext.Provider>
  );
}

export function useToast(): ToastApi {
  const ctx = useContext(ToastContext);
  if (!ctx) throw new Error("useToast fora de <ToastProvider>");
  return ctx;
}
