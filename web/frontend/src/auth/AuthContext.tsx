/**
 * Sessao do administrador: token JWT (localStorage) + usuario logado (/auth/me).
 *
 * `login` troca usuario/senha por token; `logout` limpa token e todo o cache de
 * dados. Um 401 em qualquer chamada da API (sessao expirada) tambem derruba a
 * sessao, via handler registrado no cliente HTTP.
 */

import { createContext, useCallback, useContext, useEffect, useMemo, useState, type ReactNode } from "react";
import { useQueryClient } from "@tanstack/react-query";

import { api, getToken, setToken, setUnauthorizedHandler } from "../api/client";
import { useMe } from "../api/hooks";
import type { Token, User } from "../api/types";

interface AuthValue {
  token: string | null;
  user: User | null;
  /** true enquanto ha token mas o /auth/me ainda nao respondeu */
  loading: boolean;
  login: (username: string, password: string) => Promise<void>;
  logout: () => void;
}

const AuthContext = createContext<AuthValue | null>(null);

export function AuthProvider({ children }: { children: ReactNode }) {
  const qc = useQueryClient();
  const [token, setTok] = useState<string | null>(() => getToken());
  const me = useMe(!!token);

  const logout = useCallback(() => {
    setToken(null);
    setTok(null);
    qc.clear();
  }, [qc]);

  useEffect(() => {
    setUnauthorizedHandler(logout);
    return () => setUnauthorizedHandler(null);
  }, [logout]);

  const login = useCallback(
    async (username: string, password: string) => {
      const t = await api<Token>("/auth/login", { method: "POST", form: { username, password } });
      setToken(t.access_token);
      setTok(t.access_token);
    },
    [],
  );

  const value = useMemo<AuthValue>(
    () => ({
      token,
      user: token ? (me.data ?? null) : null,
      loading: !!token && me.isPending,
      login,
      logout,
    }),
    [token, me.data, me.isPending, login, logout],
  );

  return <AuthContext.Provider value={value}>{children}</AuthContext.Provider>;
}

export function useAuth(): AuthValue {
  const ctx = useContext(AuthContext);
  if (!ctx) throw new Error("useAuth fora de <AuthProvider>");
  return ctx;
}
