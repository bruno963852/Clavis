/**
 * Conta: dados do administrador logado, troca da propria senha e lista/criacao
 * de administradores (a API ja e multi-admin). Codigos de recuperacao / reset
 * sem e-mail ficam para quando o backend os tiver.
 */

import { Plus, ShieldCheck } from "lucide-react";
import { useState, type FormEvent } from "react";

import { useAdmins, useChangePassword, useCreateAdmin } from "../api/hooks";
import type { Role } from "../api/types";
import { useAuth } from "../auth/AuthContext";
import { Pill } from "../components/ui/Badge";
import { Button } from "../components/ui/Button";
import { Card, Row } from "../components/ui/Card";
import { Field, Input, PasswordInput, Select } from "../components/ui/Field";
import { Modal } from "../components/ui/Modal";
import { useToast } from "../components/ui/Toast";
import { ROLE_LABEL, fmtFull, initials, parseTs } from "../lib/format";

const MIN_PW = 8;

export function AccountPage() {
  const { user } = useAuth();
  const admins = useAdmins();
  const [adding, setAdding] = useState(false);

  const created = parseTs(user?.created_at);
  const lastLogin = parseTs(user?.last_login_at);

  return (
    <div className="flex flex-col gap-6">
      <h1 className="text-2xl font-bold">Conta</h1>

      <div className="grid items-start gap-5 lg:grid-cols-2">
        <div className="flex flex-col gap-5">
          <Card title="Dados do administrador" className="gap-3">
            <div className="flex items-center gap-3 rounded-md border border-border bg-surface-1 p-3">
              <div className="flex h-[34px] w-[34px] items-center justify-center rounded-full bg-accent-subtle text-sm font-semibold text-accent-hover">
                {user ? initials(user.username) : "…"}
              </div>
              <div className="min-w-0 flex-1">
                <p className="truncate text-sm font-semibold">{user?.username ?? "—"}</p>
                <p className="text-xs text-fg-muted">{user ? ROLE_LABEL[user.role] ?? user.role : ""}</p>
              </div>
              {user && (
                <Pill tone="accent" dot={false}>
                  {ROLE_LABEL[user.role] ?? user.role}
                </Pill>
              )}
            </div>
            <Row label="Criado em">
              <span className="font-mono text-sm">{created ? fmtFull(created) : "—"}</span>
            </Row>
            <Row label="Último acesso">
              <span className="font-mono text-sm">{lastLogin ? fmtFull(lastLogin) : "—"}</span>
            </Row>
          </Card>

          <Card
            title="Administradores"
            action={
              <Button variant="ghost" size="sm" icon={<Plus className="h-4 w-4" />} onClick={() => setAdding(true)}>
                Adicionar
              </Button>
            }
          >
            {admins.isPending ? (
              <p className="text-sm text-fg-subtle">Carregando…</p>
            ) : admins.isError ? (
              <p className="text-sm text-danger">{admins.error.message}</p>
            ) : (
              <ul className="flex flex-col gap-2.5">
                {admins.data.map((a) => (
                  <li key={a.id} className="flex items-center gap-3 rounded-md border border-border bg-surface-1 p-3">
                    <div className="flex h-[34px] w-[34px] items-center justify-center rounded-full bg-accent-subtle text-sm font-semibold text-accent-hover">
                      {initials(a.username)}
                    </div>
                    <div className="min-w-0 flex-1">
                      <p className="truncate text-sm font-semibold">
                        {a.username}
                        {user?.id === a.id && <span className="font-normal text-fg-subtle"> · você</span>}
                      </p>
                      <p className="font-mono text-xs text-fg-muted">
                        {a.last_login_at ? `último acesso ${fmtFull(parseTs(a.last_login_at)!)}` : "nunca acessou"}
                      </p>
                    </div>
                    <Pill tone="accent" dot={false}>
                      {ROLE_LABEL[a.role] ?? a.role}
                    </Pill>
                  </li>
                ))}
              </ul>
            )}
          </Card>
        </div>

        <div className="flex flex-col gap-5">
          <ChangePasswordCard />
          <Card title="Recuperação de acesso" className="gap-3">
            <div className="flex items-start gap-3 text-sm leading-relaxed text-fg-muted">
              <ShieldCheck className="mt-0.5 h-[18px] w-[18px] shrink-0 text-fg-muted" />
              <p>
                Não há reset de senha por e-mail. Perdeu a senha? Outro administrador pode criar um novo acesso aqui; sem
                nenhum, quem tem acesso ao servidor recria o admin inicial a partir do <span className="font-mono">.env</span>.
              </p>
            </div>
          </Card>
        </div>
      </div>

      <AddAdminModal open={adding} onClose={() => setAdding(false)} />
    </div>
  );
}

function ChangePasswordCard() {
  const toast = useToast();
  const change = useChangePassword();
  const [atual, setAtual] = useState("");
  const [nova, setNova] = useState("");
  const [conf, setConf] = useState("");
  const [touched, setTouched] = useState(false);

  const novaErr = touched && nova.length < MIN_PW ? `Mínimo de ${MIN_PW} caracteres` : null;
  const confErr = touched && conf !== nova ? "As senhas não coincidem" : null;

  const submit = async (e: FormEvent) => {
    e.preventDefault();
    setTouched(true);
    if (nova.length < MIN_PW || conf !== nova || !atual) return;
    try {
      await change.mutateAsync({ senha_atual: atual, nova_senha: nova });
      toast.push({ tone: "ok", title: "Senha alterada" });
      setAtual("");
      setNova("");
      setConf("");
      setTouched(false);
    } catch (err) {
      toast.push({ tone: "danger", title: "Senha não alterada", description: err instanceof Error ? err.message : String(err) });
    }
  };

  return (
    <Card title="Alterar senha">
      <form onSubmit={submit} className="flex flex-col gap-4" noValidate>
        <Field label="Senha atual">
          {(id) => (
            <PasswordInput id={id} value={atual} onChange={(e) => setAtual(e.target.value)} autoComplete="current-password" />
          )}
        </Field>
        <Field label="Nova senha" error={novaErr}>
          {(id, desc, invalid) => (
            <PasswordInput
              id={id}
              aria-describedby={desc}
              invalid={invalid}
              value={nova}
              onChange={(e) => setNova(e.target.value)}
              autoComplete="new-password"
            />
          )}
        </Field>
        <Field label="Confirmar nova senha" error={confErr}>
          {(id, desc, invalid) => (
            <PasswordInput
              id={id}
              aria-describedby={desc}
              invalid={invalid}
              value={conf}
              onChange={(e) => setConf(e.target.value)}
              autoComplete="new-password"
            />
          )}
        </Field>
        <div className="flex justify-end">
          <Button type="submit" variant="secondary" loading={change.isPending} disabled={!atual || !nova || !conf}>
            Alterar senha
          </Button>
        </div>
      </form>
    </Card>
  );
}

function AddAdminModal({ open, onClose }: { open: boolean; onClose: () => void }) {
  const create = useCreateAdmin();
  const toast = useToast();
  const [username, setUsername] = useState("");
  const [password, setPassword] = useState("");
  const [role, setRole] = useState<Role>("admin");
  const [touched, setTouched] = useState(false);

  const uErr = touched && username.trim().length < 3 ? "Mínimo de 3 caracteres" : null;
  const pErr = touched && password.length < MIN_PW ? `Mínimo de ${MIN_PW} caracteres` : null;

  const reset = () => {
    setUsername("");
    setPassword("");
    setRole("admin");
    setTouched(false);
    create.reset();
  };
  const close = () => {
    reset();
    onClose();
  };

  const submit = async (e: FormEvent) => {
    e.preventDefault();
    setTouched(true);
    if (username.trim().length < 3 || password.length < MIN_PW) return;
    try {
      const u = await create.mutateAsync({ username: username.trim(), password, role });
      toast.push({ tone: "ok", title: `Administrador ${u.username} criado` });
      close();
    } catch {
      /* erro exibido no modal */
    }
  };

  return (
    <Modal
      open={open}
      onClose={close}
      title="Adicionar administrador"
      footer={
        <>
          <Button variant="secondary" onClick={close}>
            Cancelar
          </Button>
          <Button type="submit" form="add-admin-form" loading={create.isPending}>
            Criar
          </Button>
        </>
      }
    >
      <form id="add-admin-form" onSubmit={submit} className="flex flex-col gap-4" noValidate>
        <Field label="Usuário" error={uErr}>
          {(id, desc, invalid) => (
            <Input
              id={id}
              aria-describedby={desc}
              invalid={invalid}
              value={username}
              onChange={(e) => setUsername(e.target.value)}
              autoComplete="off"
              maxLength={64}
            />
          )}
        </Field>
        <Field label="Senha inicial" error={pErr} hint={!pErr && "Peça para trocar no primeiro acesso."}>
          {(id, desc, invalid) => (
            <PasswordInput
              id={id}
              aria-describedby={desc}
              invalid={invalid}
              value={password}
              onChange={(e) => setPassword(e.target.value)}
              autoComplete="new-password"
            />
          )}
        </Field>
        <Field label="Papel">
          {(id) => (
            <Select id={id} value={role} onChange={(e) => setRole(e.target.value as Role)}>
              <option value="admin">administrador</option>
              <option value="owner">proprietário</option>
            </Select>
          )}
        </Field>
        {create.error && (
          <p className="text-sm text-danger" role="alert">
            {create.error.message}
          </p>
        )}
      </form>
    </Modal>
  );
}
