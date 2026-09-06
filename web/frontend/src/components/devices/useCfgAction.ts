/**
 * Operacoes de configuracao com resultado REAL.
 *
 * O POST /cfg so publica; quem responde e a tranca, no topico cfg/res, que o
 * backend transforma no evento CFG_OK / CFG_FALHOU e transmite pelo WebSocket.
 * Este hook fica esperando esse evento aparecer no cache de eventos e so entao
 * avisa o usuario - a UI nunca diz "pronto" por conta propria.
 *
 * As sequencias mexem no teclado da fechadura e sao lentas: apagar todas as
 * senhas leva ~14 s e o reset e bem mais. Por isso o limite de espera e alto;
 * estourou, avisa que nao houve resposta em vez de inventar um resultado.
 */

import { useCallback, useEffect, useRef, useState } from "react";
import { useQueryClient } from "@tanstack/react-query";

import { keys, useSendCfg } from "../../api/hooks";
import type { CfgCommand, LockEvent } from "../../api/types";
import { useToast } from "../ui/Toast";

const RESPOSTA_TIMEOUT_MS = 90_000;

export function useCfgAction(pk: number) {
  const qc = useQueryClient();
  const toast = useToast();
  const send = useSendCfg(pk);
  const [rodando, setRodando] = useState<string | null>(null);
  const espera = useRef<{ desdeId: number; op: string; rotulo: string } | null>(null);
  const timer = useRef<number>();

  const limpar = useCallback(() => {
    window.clearTimeout(timer.current);
    espera.current = null;
    setRodando(null);
  }, []);

  useEffect(() => () => window.clearTimeout(timer.current), []);

  // procura a resposta da tranca entre os eventos que chegaram pelo WebSocket
  const eventos = qc.getQueryData<LockEvent[]>(keys.events(pk));
  useEffect(() => {
    const alvo = espera.current;
    if (!alvo || !eventos) return;
    const resp = eventos.find((e) => e.id > alvo.desdeId && e.tipo.startsWith("CFG_"));
    if (!resp) return;
    const ok = resp.tipo === "CFG_OK";
    limpar();
    toast.push({
      tone: ok ? "ok" : "danger",
      title: ok ? `${alvo.rotulo}: concluído` : `${alvo.rotulo}: não concluiu`,
      description: resp.detalhe ?? undefined,
    });
  }, [eventos, limpar, toast]);

  /** Envia `cmd`. `rotulo` e o nome amigavel usado nos avisos. */
  const executar = useCallback(
    async (cmd: CfgCommand, rotulo: string) => {
      const atuais = qc.getQueryData<LockEvent[]>(keys.events(pk));
      const desdeId = atuais && atuais.length ? Math.max(...atuais.map((e) => e.id)) : 0;
      try {
        await send.mutateAsync(cmd);
      } catch (e) {
        toast.push({
          tone: "danger",
          title: `${rotulo}: não enviado`,
          description: e instanceof Error ? e.message : String(e),
        });
        return false;
      }
      espera.current = { desdeId, op: cmd.op, rotulo };
      setRodando(cmd.op);
      window.clearTimeout(timer.current);
      timer.current = window.setTimeout(() => {
        if (espera.current?.op !== cmd.op) return;
        limpar();
        toast.push({
          tone: "warn",
          title: `${rotulo}: sem resposta da tranca`,
          description: "O comando foi enviado, mas a tranca não respondeu. Veja o histórico de eventos.",
        });
      }, RESPOSTA_TIMEOUT_MS);
      return true;
    },
    [pk, qc, send, toast, limpar],
  );

  return { executar, rodando, ocupado: rodando !== null || send.isPending };
}
