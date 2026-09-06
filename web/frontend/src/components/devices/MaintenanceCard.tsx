/**
 * Administracao e manutencao da fechadura: senha do admin, travamento
 * automatico, volume e restauracao ao estado inicial.
 *
 * Cuidado especifico da troca da senha do admin: a fechadura nao confirma o
 * cadastro. Se ela recusar em silencio, o firmware passa a achar que a senha e
 * a nova enquanto a fechadura continua com a antiga - e o sistema perde a
 * capacidade de abrir e de cadastrar (a senha do admin e usada nos dois). Por
 * isso a acao pede confirmacao digitada e explica o risco. O autoteste do
 * projeto tambem evita essa operacao pelo mesmo motivo.
 */

import { RefreshCw, ShieldCheck, TriangleAlert, Volume2 } from "lucide-react";
import { useState, type FormEvent } from "react";

import { Button } from "../ui/Button";
import { Card, Row } from "../ui/Card";
import { Field, Input } from "../ui/Field";
import { Modal } from "../ui/Modal";
import { useCfgAction } from "./useCfgAction";

const SENHA_RE = /^\d{6}$/;

export function MaintenanceCard({ pk, desabilitado }: { pk: number; desabilitado: boolean }) {
  const cfg = useCfgAction(pk);
  const [trocarAdmin, setTrocarAdmin] = useState(false);
  const [resetar, setResetar] = useState(false);

  return (
    <Card title="Administração e manutenção" className="gap-3.5">
      <Row label="Senha do administrador">
        <Button
          variant="secondary"
          size="sm"
          icon={<ShieldCheck className="h-4 w-4" />}
          disabled={desabilitado}
          loading={cfg.rodando === "admin-set"}
          onClick={() => setTrocarAdmin(true)}
        >
          Alterar
        </Button>
      </Row>

      <Row label="Travamento automático">
        <span className="flex gap-2">
          <Button
            variant="secondary"
            size="sm"
            disabled={desabilitado}
            loading={cfg.rodando === "travauto"}
            onClick={() => cfg.executar({ op: "travauto", ativar: true }, "Ligar travamento automático")}
          >
            Ligar
          </Button>
          <Button
            variant="secondary"
            size="sm"
            disabled={desabilitado}
            onClick={() => cfg.executar({ op: "travauto", ativar: false }, "Desligar travamento automático")}
          >
            Desligar
          </Button>
        </span>
      </Row>

      <Row label="Volume do aviso sonoro">
        <span className="flex gap-2">
          <Button
            variant="secondary"
            size="sm"
            icon={<Volume2 className="h-4 w-4" />}
            disabled={desabilitado}
            loading={cfg.rodando === "volume"}
            onClick={() => cfg.executar({ op: "volume", passos: 1 }, "Aumentar volume")}
          >
            Aumentar
          </Button>
          <Button
            variant="secondary"
            size="sm"
            disabled={desabilitado}
            onClick={() => cfg.executar({ op: "volume", passos: -1 }, "Diminuir volume")}
          >
            Diminuir
          </Button>
        </span>
      </Row>

      <p className="text-xs text-fg-subtle">
        Travamento e volume não têm retorno observável: a fechadura só responde com um bipe, que o sistema ainda não lê.
        O resultado indica que a sequência foi executada.
      </p>

      <div className="h-px bg-border" />

      <div className="flex items-start justify-between gap-3">
        <div className="flex flex-col">
          <span className="text-sm">Restaurar estado inicial</span>
          <span className="text-xs text-fg-subtle">admin 1234 · apaga usuários e visitantes</span>
        </div>
        <Button
          variant="danger-soft"
          size="sm"
          icon={<RefreshCw className="h-4 w-4" />}
          disabled={desabilitado}
          loading={cfg.rodando === "reset"}
          onClick={() => setResetar(true)}
        >
          Executar
        </Button>
      </div>

      <p className="flex items-center gap-2 text-xs text-danger">
        <TriangleAlert className="h-3.5 w-3.5 shrink-0" />
        Restaurar é destrutivo e exige a porta aberta.
      </p>

      <TrocarAdminModal
        open={trocarAdmin}
        onClose={() => setTrocarAdmin(false)}
        onConfirmar={(nova) => {
          cfg.executar({ op: "admin-set", senha: nova }, "Alterar senha do admin");
          setTrocarAdmin(false);
        }}
      />

      <Modal
        open={resetar}
        onClose={() => setResetar(false)}
        title="Restaurar estado inicial"
        icon={
          <span className="flex h-[38px] w-[38px] items-center justify-center rounded-full bg-danger-subtle text-danger">
            <TriangleAlert className="h-[18px] w-[18px]" />
          </span>
        }
        footer={
          <>
            <Button variant="secondary" onClick={() => setResetar(false)}>
              Cancelar
            </Button>
            <Button
              variant="danger"
              onClick={() => {
                cfg.executar({ op: "reset" }, "Restaurar estado inicial");
                setResetar(false);
              }}
            >
              Restaurar
            </Button>
          </>
        }
      >
        <p className="text-sm leading-relaxed text-fg-muted">
          A senha do administrador volta para <span className="font-mono">1234</span> e todas as senhas de usuário e
          visitante são apagadas. A porta precisa estar aberta e a operação leva quase um minuto.
        </p>
      </Modal>
    </Card>
  );
}

function TrocarAdminModal({
  open,
  onClose,
  onConfirmar,
}: {
  open: boolean;
  onClose: () => void;
  onConfirmar: (nova: string) => void;
}) {
  const [nova, setNova] = useState("");
  const [conf, setConf] = useState("");
  const [tocado, setTocado] = useState(false);

  const novaErro = tocado && !SENHA_RE.test(nova) ? "A senha precisa ter exatamente 6 dígitos" : null;
  const confErro = tocado && conf !== nova ? "As senhas não coincidem" : null;

  const fechar = () => {
    setNova("");
    setConf("");
    setTocado(false);
    onClose();
  };

  const enviar = (e: FormEvent) => {
    e.preventDefault();
    setTocado(true);
    if (!SENHA_RE.test(nova) || conf !== nova) return;
    onConfirmar(nova);
    setNova("");
    setConf("");
    setTocado(false);
  };

  return (
    <Modal
      open={open}
      onClose={fechar}
      title="Alterar senha do administrador"
      icon={
        <span className="flex h-[38px] w-[38px] items-center justify-center rounded-full bg-warn-subtle text-warn">
          <ShieldCheck className="h-[18px] w-[18px]" />
        </span>
      }
      footer={
        <>
          <Button variant="secondary" onClick={fechar}>
            Cancelar
          </Button>
          <Button type="submit" form="admin-set-form" disabled={!nova || !conf}>
            Alterar
          </Button>
        </>
      }
    >
      <p className="rounded-md bg-warn-subtle px-3.5 py-3 text-sm leading-relaxed text-warn">
        A fechadura não confirma a troca. Se ela recusar em silêncio, o sistema passa a usar a senha nova enquanto a
        fechadura mantém a antiga, e deixa de conseguir abrir e cadastrar remotamente. Depois de alterar,{" "}
        <strong>teste a senha nova na porta</strong>.
      </p>
      <form id="admin-set-form" onSubmit={enviar} className="flex flex-col gap-4" noValidate>
        <Field label="Nova senha do admin" error={novaErro} hint={!novaErro && "Seis dígitos."}>
          {(id, desc, invalid) => (
            <Input
              id={id}
              mono
              inputMode="numeric"
              autoComplete="off"
              placeholder="000000"
              maxLength={6}
              aria-describedby={desc}
              invalid={invalid}
              value={nova}
              onChange={(e) => setNova(e.target.value.replace(/\D/g, "").slice(0, 6))}
            />
          )}
        </Field>
        <Field label="Confirmar nova senha" error={confErro}>
          {(id, desc, invalid) => (
            <Input
              id={id}
              mono
              inputMode="numeric"
              autoComplete="off"
              placeholder="000000"
              maxLength={6}
              aria-describedby={desc}
              invalid={invalid}
              value={conf}
              onChange={(e) => setConf(e.target.value.replace(/\D/g, "").slice(0, 6))}
            />
          )}
        </Field>
      </form>
    </Modal>
  );
}
