/**
 * Casca autenticada: barra lateral (marca, navegacao, usuario, tema, sair) +
 * conteudo. E aqui que o WebSocket de tempo real e mantido vivo - uma unica
 * conexao para todas as telas, com indicador discreto no rodape da barra.
 */

import { Lock, LogOut, Moon, Sun, User } from "lucide-react";
import { NavLink, Outlet } from "react-router-dom";

import { useAuth } from "../../auth/AuthContext";
import { cx } from "../../lib/cx";
import { ROLE_LABEL, initials } from "../../lib/format";
import { useTheme } from "../../lib/theme";
import { useRealtime, type RealtimeStatus } from "../../realtime/useRealtime";
import { Wordmark } from "../ui/Logo";

const RT_LABEL: Record<RealtimeStatus, string> = {
  connected: "tempo real ativo",
  connecting: "reconectando…",
  off: "tempo real desligado",
};

function navClass({ isActive }: { isActive: boolean }): string {
  return cx(
    "flex items-center gap-3 rounded-md px-3 py-2.5 text-sm clv-transition",
    isActive ? "bg-accent-subtle font-semibold text-accent-hover" : "font-medium text-fg-muted hover:bg-surface-3 hover:text-fg",
  );
}

export function AppShell() {
  const { user, token, logout } = useAuth();
  const rt = useRealtime(token);
  const [theme, toggleTheme] = useTheme();

  return (
    <div className="flex min-h-screen flex-col md:flex-row">
      <aside className="flex shrink-0 flex-col gap-6 border-b border-border bg-surface-1 px-3.5 py-4 md:sticky md:top-0 md:h-screen md:w-60 md:border-b-0 md:border-r md:py-5">
        <div className="flex items-center justify-between px-2.5 md:block">
          <Wordmark />
          {/* no mobile a navegacao fica ao lado da marca */}
          <nav className="flex gap-1 md:hidden" aria-label="Principal">
            <NavLink to="/" end className={navClass}>
              <Lock className="h-5 w-5" /> Trancas
            </NavLink>
            <NavLink to="/conta" className={navClass}>
              <User className="h-5 w-5" /> Conta
            </NavLink>
          </nav>
        </div>

        <nav className="hidden flex-col gap-1 md:flex" aria-label="Principal">
          <NavLink to="/" end className={navClass}>
            <Lock className="h-5 w-5" /> Trancas
          </NavLink>
          <NavLink to="/conta" className={navClass}>
            <User className="h-5 w-5" /> Conta
          </NavLink>
        </nav>

        <div className="hidden flex-1 md:block" />

        <div className="hidden flex-col gap-1 border-t border-border pt-3.5 md:flex">
          <div className="flex items-center gap-2.5 px-3 py-2">
            <div className="flex h-[30px] w-[30px] items-center justify-center rounded-full bg-accent-subtle text-xs font-semibold text-accent-hover">
              {user ? initials(user.username) : "…"}
            </div>
            <div className="min-w-0 flex-1">
              <p className="truncate text-sm font-semibold">{user?.username ?? "—"}</p>
              <p className="truncate text-[11px] text-fg-subtle">{user ? ROLE_LABEL[user.role] ?? user.role : ""}</p>
            </div>
            <button
              type="button"
              onClick={toggleTheme}
              aria-label={theme === "dark" ? "Usar tema claro" : "Usar tema escuro"}
              title={theme === "dark" ? "Tema claro" : "Tema escuro"}
              className="rounded-sm p-1.5 text-fg-subtle hover:bg-surface-3 hover:text-fg clv-transition"
            >
              {theme === "dark" ? <Sun className="h-4 w-4" /> : <Moon className="h-4 w-4" />}
            </button>
          </div>
          <div className="flex items-center gap-2 px-3 text-[11px] text-fg-subtle" title={RT_LABEL[rt]}>
            <span
              className={cx(
                "h-[7px] w-[7px] rounded-full",
                rt === "connected" ? "bg-ok" : rt === "connecting" ? "bg-warn animate-pulse" : "bg-offline",
              )}
              aria-hidden
            />
            {RT_LABEL[rt]}
          </div>
          <button
            type="button"
            onClick={logout}
            className="flex items-center gap-3 rounded-md px-3 py-2 text-sm font-medium text-fg-muted hover:bg-surface-3 hover:text-fg clv-transition"
          >
            <LogOut className="h-[18px] w-[18px]" /> Sair
          </button>
        </div>

        {/* rodape compacto no mobile */}
        <div className="flex items-center justify-between gap-2 md:hidden">
          <span className="truncate text-xs text-fg-muted">{user?.username}</span>
          <div className="flex items-center gap-1">
            <button type="button" onClick={toggleTheme} aria-label="Alternar tema" className="rounded-sm p-1.5 text-fg-subtle hover:text-fg">
              {theme === "dark" ? <Sun className="h-4 w-4" /> : <Moon className="h-4 w-4" />}
            </button>
            <button type="button" onClick={logout} aria-label="Sair" className="rounded-sm p-1.5 text-fg-subtle hover:text-fg">
              <LogOut className="h-4 w-4" />
            </button>
          </div>
        </div>
      </aside>

      <main className="min-w-0 flex-1 px-5 py-6 md:px-10 md:py-8">
        <Outlet />
      </main>
    </div>
  );
}
