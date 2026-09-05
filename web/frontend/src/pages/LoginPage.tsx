/**
 * Login do administrador (OAuth2 password -> JWT). Mensagem de erro generica
 * (a API nao revela se o usuario existe). Ja logado -> vai para o dashboard.
 */

import { useState, type FormEvent } from "react";
import { Navigate, useLocation, useNavigate } from "react-router-dom";

import { useAuth } from "../auth/AuthContext";
import { Button } from "../components/ui/Button";
import { Field, Input, PasswordInput } from "../components/ui/Field";
import { LogoMark } from "../components/ui/Logo";

export function LoginPage() {
  const { token, login } = useAuth();
  const navigate = useNavigate();
  const location = useLocation();
  const [username, setUsername] = useState("");
  const [password, setPassword] = useState("");
  const [error, setError] = useState<string | null>(null);
  const [busy, setBusy] = useState(false);

  if (token) return <Navigate to="/" replace />;

  const from = (location.state as { from?: string } | null)?.from ?? "/";

  const submit = async (e: FormEvent) => {
    e.preventDefault();
    setError(null);
    setBusy(true);
    try {
      await login(username.trim(), password);
      navigate(from, { replace: true });
    } catch (err) {
      setError(err instanceof Error ? err.message : "Falha ao entrar");
    } finally {
      setBusy(false);
    }
  };

  return (
    <main className="flex min-h-screen flex-col items-center justify-center gap-7 px-4 py-10">
      <div className="flex flex-col items-center gap-3">
        <LogoMark className="h-[92px] w-[52px] text-accent" />
        <h1 className="text-2xl font-bold tracking-[0.04em]">Clavis</h1>
        <p className="text-md text-fg-muted">Painel de controle das trancas</p>
      </div>

      <form
        onSubmit={submit}
        className="flex w-full max-w-[400px] flex-col gap-[18px] rounded-lg border border-border bg-surface-1 p-7 shadow-3"
        noValidate
      >
        <Field label="Usuário">
          {(id) => (
            <Input
              id={id}
              className="bg-surface-2"
              value={username}
              onChange={(e) => setUsername(e.target.value)}
              autoComplete="username"
              autoFocus
              required
            />
          )}
        </Field>
        <Field label="Senha">
          {(id) => (
            <PasswordInput
              id={id}
              className="bg-surface-2"
              value={password}
              onChange={(e) => setPassword(e.target.value)}
              autoComplete="current-password"
              required
            />
          )}
        </Field>
        {error && (
          <p className="rounded-md bg-danger-subtle px-3 py-2 text-sm text-danger" role="alert">
            {error}
          </p>
        )}
        <Button type="submit" loading={busy} disabled={!username || !password} className="w-full">
          Entrar
        </Button>
      </form>

      <p className="text-xs text-fg-subtle">Acesso restrito a administradores</p>
    </main>
  );
}
