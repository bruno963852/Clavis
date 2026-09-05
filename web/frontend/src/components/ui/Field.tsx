/**
 * Campos de formulario: rotulo + input + dica/erro, e input de senha com o
 * botao "mostrar". Erro usa a paleta de perigo e aria-invalid.
 */

import { Eye, EyeOff } from "lucide-react";
import { forwardRef, useId, useState, type InputHTMLAttributes, type ReactNode } from "react";

import { cx } from "../../lib/cx";

interface FieldProps {
  label: string;
  hint?: ReactNode;
  error?: string | null;
  children: (id: string, describedBy: string | undefined, invalid: boolean) => ReactNode;
}

export function Field({ label, hint, error, children }: FieldProps) {
  const id = useId();
  const descId = `${id}-desc`;
  const hasDesc = !!(error || hint);
  return (
    <div className="flex flex-col gap-1.5">
      <label htmlFor={id} className="text-xs font-medium text-fg-muted">
        {label}
      </label>
      {children(id, hasDesc ? descId : undefined, !!error)}
      {error ? (
        <p id={descId} className="text-xs text-danger" role="alert">
          {error}
        </p>
      ) : hint ? (
        <p id={descId} className="text-xs text-fg-subtle">
          {hint}
        </p>
      ) : null}
    </div>
  );
}

interface InputProps extends InputHTMLAttributes<HTMLInputElement> {
  mono?: boolean;
  invalid?: boolean;
}

export const Input = forwardRef<HTMLInputElement, InputProps>(function Input(
  { mono, invalid, className, ...rest },
  ref,
) {
  return (
    <input
      ref={ref}
      aria-invalid={invalid || undefined}
      className={cx(
        "h-10 w-full rounded-sm border border-border bg-surface-1 px-3 text-md text-fg clv-transition",
        "placeholder:text-fg-subtle hover:border-border-strong focus:border-accent",
        "disabled:cursor-not-allowed disabled:opacity-60",
        invalid && "border-danger",
        mono && "font-mono text-sm",
        className,
      )}
      {...rest}
    />
  );
});

export const PasswordInput = forwardRef<HTMLInputElement, InputProps>(function PasswordInput(
  { className, ...rest },
  ref,
) {
  const [show, setShow] = useState(false);
  return (
    <div className="relative">
      <Input ref={ref} type={show ? "text" : "password"} className={cx("pr-10", className)} {...rest} />
      <button
        type="button"
        onClick={() => setShow((s) => !s)}
        aria-label={show ? "Ocultar senha" : "Mostrar senha"}
        className="absolute right-2 top-1/2 -translate-y-1/2 rounded-sm p-1 text-fg-subtle hover:text-fg clv-transition"
      >
        {show ? <EyeOff className="h-[18px] w-[18px]" /> : <Eye className="h-[18px] w-[18px]" />}
      </button>
    </div>
  );
});

/** Select com o mesmo visual do Input. */
export function Select({ className, ...rest }: InputHTMLAttributes<HTMLSelectElement> & { children: ReactNode }) {
  return (
    <select
      className={cx(
        "h-10 w-full rounded-sm border border-border bg-surface-1 px-3 text-md text-fg clv-transition",
        "hover:border-border-strong focus:border-accent",
        className,
      )}
      {...rest}
    />
  );
}
