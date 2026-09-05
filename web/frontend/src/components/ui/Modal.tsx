/**
 * Modal simples e acessivel o bastante: role=dialog, Escape fecha, clique no
 * fundo fecha (a menos que `locked`), foco vai para o painel ao abrir e o scroll
 * da pagina e travado enquanto aberto. Raio xl e sombra 3 (design system).
 */

import { X } from "lucide-react";
import { useEffect, useRef, type ReactNode } from "react";

import { cx } from "../../lib/cx";

interface Props {
  open: boolean;
  onClose: () => void;
  title: ReactNode;
  /** icone a esquerda do titulo (ex.: alerta em acoes destrutivas) */
  icon?: ReactNode;
  children: ReactNode;
  footer?: ReactNode;
  /** nao fecha por Escape/fundo (ex.: segredos exibidos uma unica vez) */
  locked?: boolean;
  wide?: boolean;
}

export function Modal({ open, onClose, title, icon, children, footer, locked, wide }: Props) {
  const panel = useRef<HTMLDivElement>(null);

  useEffect(() => {
    if (!open) return;
    const prev = document.body.style.overflow;
    document.body.style.overflow = "hidden";
    // foca o primeiro campo, senao o painel
    const first = panel.current?.querySelector<HTMLElement>("input, select, textarea, button");
    (first ?? panel.current)?.focus();
    const onKey = (e: KeyboardEvent) => {
      if (e.key === "Escape" && !locked) onClose();
    };
    window.addEventListener("keydown", onKey);
    return () => {
      document.body.style.overflow = prev;
      window.removeEventListener("keydown", onKey);
    };
  }, [open, locked, onClose]);

  if (!open) return null;

  return (
    <div
      className="fixed inset-0 z-40 flex items-center justify-center bg-black/60 p-4 backdrop-blur-sm"
      onMouseDown={(e) => {
        if (!locked && e.target === e.currentTarget) onClose();
      }}
    >
      <div
        ref={panel}
        role="dialog"
        aria-modal="true"
        tabIndex={-1}
        className={cx(
          "flex w-full flex-col gap-4 rounded-xl border border-border bg-surface-2 p-6 shadow-3 outline-none",
          wide ? "max-w-[560px]" : "max-w-[440px]",
        )}
      >
        <header className="flex items-center gap-3">
          {icon}
          <h2 className="flex-1 text-lg font-semibold">{title}</h2>
          {!locked && (
            <button
              type="button"
              onClick={onClose}
              aria-label="Fechar"
              className="rounded-sm p-1 text-fg-subtle hover:text-fg clv-transition"
            >
              <X className="h-[18px] w-[18px]" />
            </button>
          )}
        </header>
        <div className="flex flex-col gap-4">{children}</div>
        {footer && <footer className="flex justify-end gap-2.5 pt-1">{footer}</footer>}
      </div>
    </div>
  );
}
