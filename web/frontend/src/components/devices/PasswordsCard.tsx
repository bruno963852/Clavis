/**
 * Senhas de usuario e visitante da fechadura.
 *
 * Duas verdades do hardware moldam esta tela:
 *
 * 1. A FR10 nao diz quais lugares estao ocupados. O sistema NAO tem como listar
 *    as senhas cadastradas, entao a tela nao finge saber: cadastra na proxima
 *    vaga (a fechadura escolhe) e apaga por posicao informada por quem opera.
 * 2. A senha tem EXATAMENTE 6 digitos. Com outro tamanho a fechadura executa a
 *    sequencia toda e simplesmente nao grava, sem reclamar (confirmado na
 *    bancada) - por isso o campo so aceita 6 digitos.
 *
 * Cadastro e exclusao exigem a porta ABERTA; se estiver trancada, o firmware
 * abre sozinho com a senha do admin antes do fluxo.
 */

import { KeyRound, Trash, UserPlus } from "lucide-react";
import { useState, type FormEvent } from "react";

import { SLOTS, type CfgOp } from "../../api/types";
import { Button } from "../ui/Button";
import { Card } from "../ui/Card";
import { Field, Input, Select } from "../ui/Field";
import { Modal } from "../ui/Modal";
import { useCfgAction } from "./useCfgAction";

const SENHA_RE = /^\d{6}$/;

interface Props {
  pk: number;
  desabilitado: boolean;
}

export function PasswordsCard({ pk, desabilitado }: Props) {
  const cfg = useCfgAction(pk);
  const [tipo, setTipo] = useState<"usuario" | "visitante">("usuario");
  const [senha, setSenha] = useState("");
  const [tocado, setTocado] = useState(false);
  const [posUser, setPosUser] = useState(1);
  const [posVisit, setPosVisit] = useState(1);
  const [apagarTudo, setApagarTudo] = useState<null | "user" | "visit">(null);

  const senhaErro = tocado && !SENHA_RE.test(senha) ? "A senha precisa ter exatamente 6 dígitos" : null;

  const cadastrar = async (e: FormEvent) => {
    e.preventDefault();
    setTocado(true);
    if (!SENHA_RE.test(senha)) return;
    const op: CfgOp = tipo === "usuario" ? "user-add" : "visit-add";
    const ok = await cfg.executar({ op, senha }, `Cadastrar ${tipo}`);
    if (ok) {
      setSenha("");
      setTocado(false);
    }
  };

  return (
    <Card title="Senhas da fechadura" className="gap-4">
      <form onSubmit={cadastrar} className="flex flex-col gap-3" noValidate>
        <div className="flex flex-col gap-3 sm:flex-row sm:items-end">
          <div className="sm:w-40">
            <Field label="Tipo">
              {(id) => (
                <Select id={id} value={tipo} onChange={(e) => setTipo(e.target.value as "usuario" | "visitante")}>
                  <option value="usuario">Usuário</option>
                  <option value="visitante">Visitante</option>
                </Select>
              )}
            </Field>
          </div>
          <div className="flex-1">
            <Field
              label="Nova senha"
              error={senhaErro}
              hint={!senhaErro && (tipo === "visitante" ? "Visitante abre uma única vez." : "Seis dígitos.")}
            >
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
                  value={senha}
                  onChange={(e) => setSenha(e.target.value.replace(/\D/g, "").slice(0, 6))}
                />
              )}
            </Field>
          </div>
          <Button
            type="submit"
            icon={<UserPlus className="h-4 w-4" />}
            disabled={desabilitado}
            loading={cfg.rodando === "user-add" || cfg.rodando === "visit-add"}
          >
            Cadastrar
          </Button>
        </div>
      </form>

      <div className="h-px bg-border" />

      <div className="flex flex-col gap-3">
        <p className="text-sm text-fg-muted">
          A fechadura guarda até quatro senhas de cada tipo e não informa quais posições estão ocupadas. Escolha a
          posição que deseja apagar.
        </p>
        <ApagarLinha
          rotulo="Apagar usuário"
          pos={posUser}
          setPos={setPosUser}
          desabilitado={desabilitado}
          carregando={cfg.rodando === "user-del"}
          onApagar={() => cfg.executar({ op: "user-del", pos: posUser }, `Apagar usuário ${posUser}`)}
        />
        <ApagarLinha
          rotulo="Apagar visitante"
          pos={posVisit}
          setPos={setPosVisit}
          desabilitado={desabilitado}
          carregando={cfg.rodando === "visit-del"}
          onApagar={() => cfg.executar({ op: "visit-del", pos: posVisit }, `Apagar visitante ${posVisit}`)}
        />
      </div>

      <div className="flex flex-wrap gap-2.5">
        <Button
          variant="danger-soft"
          size="sm"
          icon={<Trash className="h-4 w-4" />}
          disabled={desabilitado}
          loading={cfg.rodando === "user-del-all"}
          onClick={() => setApagarTudo("user")}
        >
          Apagar todos os usuários
        </Button>
        <Button
          variant="danger-soft"
          size="sm"
          icon={<Trash className="h-4 w-4" />}
          disabled={desabilitado}
          loading={cfg.rodando === "visit-del-all"}
          onClick={() => setApagarTudo("visit")}
        >
          Apagar todos os visitantes
        </Button>
      </div>

      <p className="text-xs text-fg-subtle">
        A fechadura não confirma o cadastro: ela avisa apenas que a sequência foi executada. Para ter certeza, teste a
        senha nova na porta.
      </p>

      <Modal
        open={apagarTudo !== null}
        onClose={() => setApagarTudo(null)}
        title={apagarTudo === "visit" ? "Apagar todos os visitantes" : "Apagar todos os usuários"}
        icon={
          <span className="flex h-[38px] w-[38px] items-center justify-center rounded-full bg-danger-subtle text-danger">
            <KeyRound className="h-[18px] w-[18px]" />
          </span>
        }
        footer={
          <>
            <Button variant="secondary" onClick={() => setApagarTudo(null)}>
              Cancelar
            </Button>
            <Button
              variant="danger"
              onClick={() => {
                const op: CfgOp = apagarTudo === "visit" ? "visit-del-all" : "user-del-all";
                cfg.executar({ op }, apagarTudo === "visit" ? "Apagar visitantes" : "Apagar usuários");
                setApagarTudo(null);
              }}
            >
              Apagar
            </Button>
          </>
        }
      >
        <p className="text-sm leading-relaxed text-fg-muted">
          Todas as senhas de {apagarTudo === "visit" ? "visitante" : "usuário"} serão apagadas da fechadura. A senha do
          administrador não é afetada. A operação leva alguns segundos e exige a porta aberta.
        </p>
      </Modal>
    </Card>
  );
}

function ApagarLinha({
  rotulo,
  pos,
  setPos,
  onApagar,
  desabilitado,
  carregando,
}: {
  rotulo: string;
  pos: number;
  setPos: (n: number) => void;
  onApagar: () => void;
  desabilitado: boolean;
  carregando: boolean;
}) {
  return (
    <div className="flex items-center gap-3">
      <span className="flex-1 text-sm">{rotulo}</span>
      <div className="w-24">
        <Select value={pos} onChange={(e) => setPos(Number(e.target.value))} aria-label={`${rotulo}: posição`}>
          {SLOTS.map((n) => (
            <option key={n} value={n}>
              posição {n}
            </option>
          ))}
        </Select>
      </div>
      <Button variant="secondary" size="sm" disabled={desabilitado} loading={carregando} onClick={onApagar}>
        Apagar
      </Button>
    </div>
  );
}
