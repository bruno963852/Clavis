/** Card padrao: surface-2, borda, raio lg. `title` opcional na primeira linha. */

import type { HTMLAttributes, ReactNode } from "react";

import { cx } from "../../lib/cx";

interface Props extends Omit<HTMLAttributes<HTMLElement>, "title"> {
  title?: ReactNode;
  /** acao no canto direito do titulo */
  action?: ReactNode;
  dense?: boolean;
}

export function Card({ title, action, dense, className, children, ...rest }: Props) {
  return (
    <section
      className={cx(
        "flex flex-col gap-3.5 rounded-lg border border-border bg-surface-2",
        dense ? "p-5" : "p-6",
        className,
      )}
      {...rest}
    >
      {(title || action) && (
        <header className="flex items-center justify-between gap-3">
          {title && <h2 className="text-base font-semibold">{title}</h2>}
          {action}
        </header>
      )}
      {children}
    </section>
  );
}

/** Linha "rotulo ..... valor" usada nos cards de metadados. */
export function Row({ label, children }: { label: ReactNode; children: ReactNode }) {
  return (
    <div className="flex items-center justify-between gap-4 text-sm">
      <span className="text-fg-muted">{label}</span>
      <span className="min-w-0 truncate text-right">{children}</span>
    </div>
  );
}
